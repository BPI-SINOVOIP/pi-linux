/*
* SPDX-FileCopyrightText: 2022 Unisoc (Shanghai) Technologies Co., Ltd
* SPDX-License-Identifier: LicenseRef-Unisoc-General-1.0
*
* Copyright 2022 Unisoc (Shanghai) Technologies Co., Ltd.
* Licensed under the Unisoc General Software License, version 1.0 (the License);
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
* https://www.unisoc.com/en_us/license/UNISOC_GENERAL_LICENSE_V1.0-EN_US
* Software distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OF ANY KIND, either express or implied.
* See the Unisoc General Software License, version 1.0 for more details.
*/

#ifndef __XTLIB_LOADER_H__
#define __XTLIB_LOADER_H__

#ifdef __cplusplus
extern "C" {
#endif

	typedef int xt_int;
	typedef unsigned int xt_uint;
	typedef unsigned int xt_ptr;
	typedef struct xtlib_packaged_library xtlib_packaged_library;
	typedef xt_ptr(*memset_func_ex) (xt_ptr s, int c, unsigned int n, void *user);
	typedef xt_ptr(*memcpy_func_ex) (xt_ptr dest, const void *src, unsigned int n, void *user);
	typedef xt_ptr(*memset_func) (xt_ptr s, int c, unsigned int n);
	typedef xt_ptr(*memcpy_func) (xt_ptr dest, const void *src, unsigned int n);

	/* Error handling */
	enum {
		XTLIB_NO_ERR = 0,
		XTLIB_NOT_DYNAMIC = 1,
		XTLIB_NOT_ELF = 2,
		XTLIB_NO_DYNAMIC_SEGMENT = 3,
	};

	typedef struct xtlib_pil_info {
		xt_ptr  dst_addr;
		unsigned int src_offs;
		xt_ptr  dst_data_addr;
		unsigned int src_data_offs;
		xt_ptr  start_sym;
		xt_ptr  text_addr;
		xt_ptr  init;
		xt_ptr  fini;
		xt_ptr  rel;
		int  rela_count;
		xt_ptr  hash;
		xt_ptr  symtab;
		xt_ptr  strtab;
		int  align;
	} xtlib_pil_info;

	unsigned int xtlib_pi_library_size(xtlib_packaged_library *library);
	xt_ptr xtlib_host_load_pi_library(
		xtlib_packaged_library *library,
		xt_ptr destination_address,
		xtlib_pil_info *lib_info,
		memcpy_func_ex mcpy_fn,
		memset_func_ex mset_fn,
		void *user);

#ifdef __cplusplus
}
#endif
#endif
