// SPDX-License-Identifier: GPL-2.0
/*
 * M2C backport（2026-11-15）：openat2(2)，上游 5.6 引入（fddb5d430ad9 "open: introduce openat2(2) syscall"）。
 *
 * GNU tar 1.35 等新的使用者空間解包時以 openat2(RESOLVE_BENEATH…) 開父目錄，5.4 回 ENOSYS 而且不退回 openat，
 * 解不開任何子目錄（v8 實機 openSUSE Tumbleweed 上 tar -x 失敗：Cannot mkdir: Function not implemented）。
 *
 * 上游以改寫 fs/namei.c 實作 RESOLVE_*（LOOKUP_NO_SYMLINKS、LOOKUP_BENEATH、LOOKUP_IN_ROOT…）。這裡不動 namei 既有路徑，
 * 參數檢查與上游 build_open_flags() 相同；有 RESOLVE_* 時逐一路徑元件查找：
 *   - 每個元件以 vfs_path_lookup(目前目錄, 元件, 0) 查找（會跨進掛載點、不跟隨符號連結），符號連結由這裡讀出內容接回
 *     剩餘路徑（上限 MAXSYMLINKS），目錄以堆疊保存；
 *   - RESOLVE_BENEATH：絕對路徑、絕對符號連結、走出起點的 ".." 回 -EXDEV；RESOLVE_IN_ROOT：起點當根目錄
 *     （絕對路徑與絕對符號連結從起點算，".." 停在起點）；兩者都禁止 magic link（同上游）；
 *   - RESOLVE_NO_SYMLINKS：任何符號連結回 -ELOOP（最後一個元件有 O_NOFOLLOW 時照 open 的規則）；
 *   - RESOLVE_NO_MAGICLINKS：procfs 的 magic link（/proc/<pid>/ 下的 fd、exe、cwd、root、map_files、ns 連結）回 -ELOOP；
 *   - RESOLVE_NO_XDEV：每一步（含 ".." 與最後一個元件）都不能離開起點所在的掛載，否則 -EXDEV。
 * 與上游的差別（都只會更嚴格）：BENEATH／IN_ROOT 的 ".." 依已走過的目錄回上一層，不重新查找實體的上層；
 * 查找途中路徑被改名或換成符號連結時回錯誤，而不是重試。沒有 RESOLVE_* 時與上游相同（檢查參數後走一般的 open）。
 */
#include <linux/syscalls.h>
#include <linux/fs.h>
#include <linux/fs_struct.h>
#include <linux/namei.h>
#include <linux/mount.h>
#include <linux/file.h>
#include <linux/fsnotify.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/proc_fs.h>
#include <linux/magic.h>
#include <linux/fcntl.h>
#include <uapi/linux/openat2.h>
#include "internal.h"

#define O2_VALID_RESOLVE (RESOLVE_NO_XDEV | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_SYMLINKS | \
			  RESOLVE_BENEATH | RESOLVE_IN_ROOT)
#define O2_PATH_FLAGS	(O_DIRECTORY | O_NOFOLLOW | O_PATH | O_CLOEXEC)
#define O2_MAX_DEPTH	512

struct o2_walk {
	struct path *stack;	/* stack[0]＝起點（或 IN_ROOT 的根），之後是走進去的目錄 */
	int depth;		/* -1＝還沒有起點 */
	unsigned int resolve;
	struct vfsmount *mnt0;	/* RESOLVE_NO_XDEV 的起點掛載 */
	struct path fsroot;	/* 行程的根目錄（chroot） */
	umode_t mode;
};

/* 上游 build_open_flags() 對 openat2 的檢查：不認得的旗標、不需要的 mode 都回 -EINVAL */
static int o2_check(const struct open_how *how)
{
	u64 flags = how->flags;

	if (flags & ~(u64)VALID_OPEN_FLAGS)
		return -EINVAL;
	if (how->resolve & ~(u64)O2_VALID_RESOLVE)
		return -EINVAL;
	if ((how->resolve & RESOLVE_BENEATH) && (how->resolve & RESOLVE_IN_ROOT))
		return -EINVAL;
	if (flags & (O_CREAT | __O_TMPFILE)) {
		if (how->mode & ~(u64)S_IALLUGO)
			return -EINVAL;
	} else if (how->mode != 0) {
		return -EINVAL;
	}
	if (flags & __O_TMPFILE) {
		if ((flags & O_TMPFILE_MASK) != O_TMPFILE)
			return -EINVAL;
		if (!(ACC_MODE(flags) & MAY_WRITE))
			return -EINVAL;
	} else if (flags & O_PATH) {
		if (flags & ~(u64)O2_PATH_FLAGS)
			return -EINVAL;
	}
	return 0;
}

static void o2_unwind(struct o2_walk *w, int to)
{
	while (w->depth > to)
		path_put(&w->stack[w->depth--]);
}

/* 起點換成 p（絕對符號連結跳到行程的根目錄） */
static void o2_reset(struct o2_walk *w, const struct path *p)
{
	o2_unwind(w, 0);
	path_put(&w->stack[0]);
	w->stack[0] = *p;
	path_get(&w->stack[0]);
}

/* ".."：BENEATH／IN_ROOT 只回到走過的上一層；沒有範圍限制時照 follow_dotdot() 往實體的上一層（不越過行程的根目錄） */
static int o2_dotdot(struct o2_walk *w)
{
	struct path p;

	if (w->depth > 0) {
		path_put(&w->stack[w->depth--]);
		return 0;
	}
	if (w->resolve & RESOLVE_BENEATH)
		return -EXDEV;
	if (w->resolve & RESOLVE_IN_ROOT)
		return 0;
	p = w->stack[0];
	path_get(&p);
	for (;;) {
		if (path_equal(&p, &w->fsroot))
			break;
		if (p.dentry != p.mnt->mnt_root) {
			struct dentry *old = p.dentry;

			p.dentry = dget_parent(old);
			dput(old);
			break;
		}
		if (!follow_up(&p))
			break;
	}
	while (d_mountpoint(p.dentry) && follow_down_one(&p))
		;
	if ((w->resolve & RESOLVE_NO_XDEV) && p.mnt != w->mnt0) {
		path_put(&p);
		return -EXDEV;
	}
	path_put(&w->stack[0]);
	w->stack[0] = p;
	return 0;
}

static struct file *o2_open_last(struct o2_walk *w, const char *comp, int flags, bool nofollow)
{
	struct path *cur = &w->stack[w->depth];

	return file_open_root(cur->dentry, cur->mnt, comp, nofollow ? flags | O_NOFOLLOW : flags, w->mode);
}

static bool o2_magic_link(struct dentry *dentry)
{
	struct inode *inode = d_backing_inode(dentry);

	return inode && inode->i_sb->s_magic == PROC_SUPER_MAGIC && proc_is_magic_link(inode);
}

static long o2_resolve_open(int dfd, const char __user *filename, const struct open_how *how)
{
	struct o2_walk w = { .depth = -1, .resolve = how->resolve, .mode = how->mode };
	int flags = how->flags;
	struct filename *name;
	struct file *file = NULL;
	char *buf = NULL, *tmp = NULL, *p;
	char comp[NAME_MAX + 1];
	int links = 0;
	long err;

	name = getname(filename);
	if (IS_ERR(name))
		return PTR_ERR(name);
	get_fs_root(current->fs, &w.fsroot);
	buf = kmalloc(PATH_MAX, GFP_KERNEL);
	tmp = kmalloc(PATH_MAX, GFP_KERNEL);
	w.stack = kmalloc_array(O2_MAX_DEPTH, sizeof(*w.stack), GFP_KERNEL);
	err = -ENOMEM;
	if (!buf || !tmp || !w.stack)
		goto out;
	err = -ENAMETOOLONG;
	if (strscpy(buf, name->name, PATH_MAX) < 0)
		goto out;
	err = -ENOENT;
	if (!buf[0])
		goto out;

	if (buf[0] == '/' && (w.resolve & RESOLVE_BENEATH)) {
		err = -EXDEV;
		goto out;
	} else if (buf[0] == '/' && !(w.resolve & RESOLVE_IN_ROOT)) {
		w.stack[0] = w.fsroot;
		path_get(&w.stack[0]);
	} else if (dfd == AT_FDCWD) {
		get_fs_pwd(current->fs, &w.stack[0]);
	} else {
		struct fd f = fdget_raw(dfd);

		err = -EBADF;
		if (!f.file)
			goto out;
		if (!d_can_lookup(f.file->f_path.dentry)) {
			fdput(f);
			err = -ENOTDIR;
			goto out;
		}
		w.stack[0] = f.file->f_path;
		path_get(&w.stack[0]);
		fdput(f);
	}
	w.depth = 0;
	w.mnt0 = w.stack[0].mnt;

	p = buf;
	for (;;) {
		struct path *cur = &w.stack[w.depth];
		struct path next;
		const char *s, *q;
		size_t len;
		bool last, must_dir, magic = false;

		while (*p == '/')
			p++;
		if (!*p) {
			/* 結尾是 /、"." 或 ".."：開目前的目錄 */
			file = o2_open_last(&w, ".", flags, false);
			break;
		}
		s = p;
		while (*p && *p != '/')
			p++;
		len = p - s;
		err = -ENAMETOOLONG;
		if (len > NAME_MAX)
			goto out;
		memcpy(comp, s, len);
		comp[len] = '\0';
		for (q = p; *q == '/'; q++)
			;
		last = !*q;
		must_dir = last && *p == '/';

		if (len == 1 && comp[0] == '.')
			continue;
		if (len == 2 && comp[0] == '.' && comp[1] == '.') {
			err = o2_dotdot(&w);
			if (err)
				goto out;
			continue;
		}

		err = vfs_path_lookup(cur->dentry, cur->mnt, comp, 0, &next);
		if (err == -ENOENT && last && (flags & O_CREAT)) {
			file = o2_open_last(&w, comp, must_dir ? flags | O_DIRECTORY : flags, true);
			break;
		}
		if (err)
			goto out;
		if ((w.resolve & RESOLVE_NO_XDEV) && next.mnt != w.mnt0) {
			path_put(&next);
			err = -EXDEV;
			goto out;
		}

		if (d_is_symlink(next.dentry)) {
			DEFINE_DELAYED_CALL(done);
			const char *t;
			bool abs;
			int n;

			if (last && !must_dir && (flags & O_NOFOLLOW)) {
				path_put(&next);
				file = o2_open_last(&w, comp, flags, true);
				break;
			}
			err = -ELOOP;
			if ((w.resolve & RESOLVE_NO_SYMLINKS) || ++links > MAXSYMLINKS) {
				path_put(&next);
				goto out;
			}
			if (o2_magic_link(next.dentry)) {
				path_put(&next);
				if (w.resolve & (RESOLVE_NO_MAGICLINKS | RESOLVE_BENEATH | RESOLVE_IN_ROOT))
					goto out;
				/* 沒有禁止 magic link：交給一般的路徑查找跟隨（nd_jump_link） */
				err = vfs_path_lookup(cur->dentry, cur->mnt, comp, LOOKUP_FOLLOW, &next);
				if (err)
					goto out;
				if ((w.resolve & RESOLVE_NO_XDEV) && next.mnt != w.mnt0) {
					path_put(&next);
					err = -EXDEV;
					goto out;
				}
				magic = true;
				goto target;
			}
			t = vfs_get_link(next.dentry, &done);
			path_put(&next);
			if (IS_ERR(t)) {
				err = PTR_ERR(t);
				goto out;
			}
			abs = t[0] == '/';
			n = snprintf(tmp, PATH_MAX, "%s/%s", t, p);
			do_delayed_call(&done);
			err = -ENAMETOOLONG;
			if (n >= PATH_MAX)
				goto out;
			swap(buf, tmp);
			p = buf;
			if (abs) {
				err = -EXDEV;
				if (w.resolve & RESOLVE_BENEATH)
					goto out;
				if (w.resolve & RESOLVE_IN_ROOT) {
					o2_unwind(&w, 0);
				} else {
					o2_reset(&w, &w.fsroot);
					if ((w.resolve & RESOLVE_NO_XDEV) && w.fsroot.mnt != w.mnt0)
						goto out;
				}
			}
			continue;
		}
target:
		if (last) {
			path_put(&next);
			/* magic link 已確認允許，最後一步交給 open 自己跟隨；其餘加 O_NOFOLLOW，查找後被換成符號連結就失敗 */
			file = o2_open_last(&w, comp, must_dir ? flags | O_DIRECTORY : flags, !magic);
			break;
		}
		err = -ENOTDIR;
		if (!d_can_lookup(next.dentry)) {
			path_put(&next);
			goto out;
		}
		err = -ENAMETOOLONG;
		if (w.depth + 1 >= O2_MAX_DEPTH) {
			path_put(&next);
			goto out;
		}
		w.stack[++w.depth] = next;
	}

	if (IS_ERR(file)) {
		err = PTR_ERR(file);
		goto out;
	}
	if ((w.resolve & RESOLVE_NO_XDEV) && file->f_path.mnt != w.mnt0) {
		fput(file);
		err = -EXDEV;
		goto out;
	}
	err = get_unused_fd_flags(flags);
	if (err < 0) {
		fput(file);
		goto out;
	}
	fsnotify_open(file);
	fd_install(err, file);
out:
	if (w.depth >= 0) {
		o2_unwind(&w, 0);
		path_put(&w.stack[0]);
	}
	path_put(&w.fsroot);
	kfree(w.stack);
	kfree(tmp);
	kfree(buf);
	putname(name);
	return err;
}

SYSCALL_DEFINE4(openat2, int, dfd, const char __user *, filename,
		struct open_how __user *, how, size_t, usize)
{
	struct open_how tmp;
	int err;

	BUILD_BUG_ON(sizeof(struct open_how) < OPEN_HOW_SIZE_VER0);
	BUILD_BUG_ON(sizeof(struct open_how) != OPEN_HOW_SIZE_LATEST);

	if (unlikely(usize < OPEN_HOW_SIZE_VER0))
		return -EINVAL;
	err = copy_struct_from_user(&tmp, sizeof(tmp), how, usize);
	if (err)
		return err;
	err = o2_check(&tmp);
	if (err)
		return err;
	/* O_LARGEFILE is only allowed for non-O_PATH. */
	if (!(tmp.flags & O_PATH) && force_o_largefile())
		tmp.flags |= O_LARGEFILE;
	if (!tmp.resolve)
		return do_sys_open(dfd, filename, tmp.flags, tmp.mode);
	return o2_resolve_open(dfd, filename, &tmp);
}
