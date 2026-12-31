/**
 * Wolfenstein: Enemy Territory GPL Source Code
 * Copyright (C) 1999-2010 id Software LLC, a ZeniMax Media company.
 *
 * ET: Legacy
 * Copyright (C) 2012-2024 ET:Legacy team <mail@etlegacy.com>
 *
 * This file is part of ET: Legacy - http://www.etlegacy.com
 *
 * ET: Legacy is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * ET: Legacy is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with ET: Legacy. If not, see <http://www.gnu.org/licenses/>.
 *
 * In addition, Wolfenstein: Enemy Territory GPL Source Code is also
 * subject to certain additional terms. You should have received a copy
 * of these additional terms immediately following the terms and conditions
 * of the GNU General Public License which accompanied the source code.
 * If not, please request a copy in writing from id Software at the address below.
 *
 * id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
 *
 * @file sys_loadlib.h
 */

#ifndef INCLUDE_SYS_LOADLIB_H
#define INCLUDE_SYS_LOADLIB_H

#if !defined (DEDICATED)
#    include "../sdl/sdl_defs.h"
#endif

#ifdef _WIN32
#    include <windows.h>
void *Sys_LoadLibrary(const char *library);
#    define Sys_UnloadLibrary(h)     FreeLibrary((HMODULE)h)
void *Sys_LoadFunction(void *handle, const char *name);
const char *Sys_LibraryError(void);
qboolean Sys_LibraryBlocked(void);
#else
#    include <dlfcn.h>
#    define Sys_LoadLibrary(f)   dlopen(f, RTLD_NOW)
#    define Sys_UnloadLibrary(h)     dlclose(h)
#    define Sys_LoadFunction(h, fn)   dlsym(h, fn)
#    define Sys_LibraryError()   dlerror()
#    define Sys_LibraryBlocked()   qfalse
#endif

#endif // #ifndef INCLUDE_SYS_LOADLIB_H
