/*
 *SPDX-License-Identifier: GPL-2.0-only

 *Copyright 2016-2023 Unisoc (Shanghai) Technologies Co., Ltd

 *Unisoc(Shanghai) Technologies Co.Ltd

 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

extern int minidump_save_extend_information(const char *name,
						unsigned long paddr_start,
						unsigned long paddr_end);

extern int minidump_change_extend_information(const char *name,
		unsigned long paddr_start,
		unsigned long paddr_end);

extern int last_kmsg_init(void);

extern void last_kmsg_exit(void);

extern char *ylog_buffer;
#define DEVICE_NAME_YLOG "ylog_buffer"
#define YLOG_BUF_SIZE (1 * 1024 * 1024)

#ifdef CONFIG_SPRD_SYSDUMP
/*
 * save per-cpu's stack and regs in sysdump.
 *
 * @cpu:	the cpu number;
 *
 * @pregs:	pt_regs.
 */
extern void sprd_dump_stack_reg(int cpu, struct pt_regs *pregs);
extern void sprd_dump_task_stats(void);
extern void sprd_dump_runqueues(void);
extern void sprd_dump_io(void);
/*
 * save meminfo in sysdump.
 */
extern void sprd_dump_mem_stat(void);
extern void sprd_dump_meminfo(void);
extern void sprd_dump_vmstat(void);
extern void sprd_dump_buddyinfo(void);
extern void sprd_dump_zoneinfo(void);
extern void sprd_dump_pagetypeinfo(void);
extern struct seq_buf *sprd_mem_seq_buf;
/*
 * save proc/interrupts in sysdump.
 */
extern void sprd_dump_interrupts(void);
extern struct seq_buf *sprd_irqstat_seq_buf;
/*
 * update current task's stack's phy addr in sysdump.
 */
extern void minidump_update_current_stack(int cpu, struct pt_regs *regs);
#else
static inline void sprd_dump_stack_reg(int cpu, struct pt_regs *pregs) {}
static inline void sprd_dump_task_stats(void) {}
static inline void sprd_dump_runqueues(void) {}
static inline void sprd_dump_mem_stat(void) {}
static inline void sprd_dump_meminfo(void) {}
static inline void sprd_dump_vmstat(void) {}
static inline void sprd_dump_buddyinfo(void) {}
static inline void sprd_dump_zoneinfo(void) {}
static inline void sprd_dump_pagetypeinfo(void) {}
static inline void sprd_dump_interrupts(void) {}
static inline void sprd_dump_io(void) {}
static inline void minidump_update_current_stack(int cpu, struct pt_regs *regs) {}
#endif

