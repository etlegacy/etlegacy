/*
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
 */
/**
 * @file common.c
 * @brief Misc functions used in client and server
 */

#include "q_shared.h"
#include "qcommon.h"
#include <setjmp.h>

#ifndef DEDICATED
#include "../sys/sys_local.h"
#include "../sdl/sdl_defs.h"
#include "../client/client.h"
#endif
#include "../server/server.h"

#ifdef FEATURE_TRACKER
#include "../server/sv_tracker.h"
#endif

#if defined (_WIN32)
#   include <winsock2.h>
#   include "../sys/sys_win32.h"
#   define Win_ShowConsole(x, y) Sys_ShowConsoleWindow(x, y)
#else
#   include <netinet/in.h>
#   include <sys/stat.h> // umask
#   include <unistd.h> // getpid()
#   define Win_ShowConsole(x, y)
#endif

#include "q_unicode.h"

#ifdef FEATURE_DBMS
#include "../db/db_sql.h"
#endif

// NOTE: if protocol gets bumped please add 84 to the list before 0
// 2.55 82, 2.56 83, 2.6 84
int demo_protocols[] =
{ 83, 0 };

// #define MAX_NUM_ARGVS   50

#define MIN_DEDICATED_COMHUNKMEGS   1
#define MIN_COMHUNKMEGS             64

#ifdef FEATURE_RENDERER2
#define DEF_COMHUNKMEGS             512
#else
#define DEF_COMHUNKMEGS             128
#endif

#ifdef DEDICATED
#define DEF_COMZONEMEGS             24
#else
#define DEF_COMZONEMEGS             64
#endif

#define DEF_COMHUNKMEGS_S           XSTRING(DEF_COMHUNKMEGS)
#define DEF_COMZONEMEGS_S           XSTRING(DEF_COMZONEMEGS)


jmp_buf abortframe;     // an ERR_DROP occured, exit the entire frame

void CL_ShutdownCGame(void);

static fileHandle_t logfile;
fileHandle_t        com_journalFile;        // events are written here
fileHandle_t        com_journalDataFile;    // config files are written here

cvar_t *com_ansiColor;              // set console color

cvar_t *com_crashed = NULL;         // set in case of a crash, prevents CVAR_UNSAFE variables from being set from a cfg
                                    // explicit NULL to make win32 teh happy

cvar_t *com_ignorecrash = NULL;     // let experienced users ignore crashes, explicit NULL to make win32 teh happy
cvar_t *com_pid;                    // process id
cvar_t *com_pidfile;                // full path to the pid file

cvar_t *com_viewlog;
cvar_t *com_speeds;
cvar_t *com_developer;
cvar_t *com_dedicated;
cvar_t *com_timescale;
cvar_t *com_fixedtime;
cvar_t *com_journal;
cvar_t *com_maxfps;
cvar_t *com_maxfpsUnfocused;
cvar_t *com_maxfpsMinimized;
cvar_t *com_timedemo;
cvar_t *com_sv_running;
cvar_t *com_cl_running;
cvar_t *com_logfile;        // 1 = buffer log, 2 = flush after each print
cvar_t *com_showtrace;
cvar_t *com_version;
cvar_t *com_buildScript;    // for automated data building scripts
cvar_t *con_drawnotify;
cvar_t *con_numNotifies;
cvar_t *com_introPlayed;
cvar_t *com_unfocused;
cvar_t *com_minimized;
#if idppc
cvar_t *com_altivec;
#endif
cvar_t *cl_paused;
cvar_t *sv_paused;

cvar_t *com_motd;
cvar_t *com_motdString;
cvar_t *com_updateavailable;
cvar_t *com_updatemessage;
cvar_t *com_updatefiles;

#if idx64
int (*Q_VMftol)(void); // Unused in ET:L. Used in ioquake’s VM code
#elif id386
//long (QDECL *Q_ftol)(float f);
int(QDECL * Q_VMftol)(void);  // Unused.
void(QDECL * Q_SnapVector)(vec3_t vec);
#endif

cvar_t *com_recommendedSet;

#ifdef DEDICATED
cvar_t *com_watchdog;
cvar_t *com_watchdog_cmd;
#endif

cvar_t *com_hunkused;

cvar_t *com_masterServer;
cvar_t *com_motdServer;
cvar_t *com_updateServer;
cvar_t *com_downloadURL;

// com_speeds times
int time_game;
int time_frontend;          // renderer frontend time
int time_backend;           // renderer backend time

int     com_frameTime;
int64_t com_frameTimeUS;
int     com_frameNumber;
int     com_expectedhunkusage;
int     com_hunkusedvalue;

qboolean com_errorEntered;
qboolean com_fullyInitialized;
qboolean com_noConfigWrite = qfalse;  // No automatic or scripted config writing for this session

char com_errorMessage[MAX_PRINT_MSG];

void Com_WriteConfig_f(void);
void CIN_CloseAllVideos(void);
static void Com_VersionInfo_f(void);

//============================================================================

static char         *rd_buffer;
static unsigned int rd_buffersize;
static void         (*rd_flush)(char *buffer);

/**
 * @brief Com_BeginRedirect
 * @param[in] buffer
 * @param[in] buffersize
 * @param[in] flush Function pointer
 */
void Com_BeginRedirect(char *buffer, size_t buffersize, void (*flush)(char *))
{
	if (!buffer || !buffersize || !flush)
	{
		return;
	}
	rd_buffer     = buffer;
	rd_buffersize = buffersize;
	rd_flush      = flush;

	*rd_buffer = 0;
}

/**
 * @brief Com_EndRedirect
 */
void Com_EndRedirect(void)
{
	if (rd_flush)
	{
		rd_flush(rd_buffer);
	}

	rd_buffer     = NULL;
	rd_buffersize = 0;
	rd_flush      = NULL;
}

/**
 * @brief Both client and server can use this, and it will output to the appropriate place.
 *
 * A raw string should NEVER be passed as fmt, because of "%f" type crashers.
 *
 * @param[in] fmt
 */
void QDECL Com_Printf(const char *fmt, ...)
{
	va_list         argptr;
	char            buffer[MAX_PRINT_MSG];
	char            *msg, *bufferEnd, *tmpMsg;
	static qboolean opening_qconsole = qfalse;
	static qboolean lineWasEnded     = qtrue;
	int             timestamp;

#ifdef DEDICATED
	timestamp = svs.time;
#else
	timestamp = cl.snap.serverTime;
#endif

	// write message timestamp
	msg = buffer + Com_sprintf(buffer, sizeof(buffer), "%8i ", timestamp);

	va_start(argptr, fmt);
	bufferEnd = msg + Q_vsnprintf(msg, sizeof(buffer) - (msg - buffer), fmt, argptr);
	va_end(argptr);

	if (rd_buffer)
	{
		if ((strlen(msg) + strlen(rd_buffer)) > (rd_buffersize - 1))
		{
			rd_flush(rd_buffer);
			*rd_buffer = 0;
		}
		Q_strcat(rd_buffer, rd_buffersize, msg);
		// only flush the rcon buffer when it's necessary, avoid fragmenting
		//rd_flush(rd_buffer);
		//*rd_buffer = 0;
		return;
	}

	// Simple trick to make sure that no extended ascii gets to the output.
	tmpMsg = Q_Extended_To_UTF8(msg);
	if (tmpMsg != msg)
	{
		Q_strncpyz(msg, tmpMsg, sizeof(buffer) - (msg - buffer));
	}

	// echo to console if we're not a dedicated server
#ifndef DEDICATED
	CL_ConsolePrint(msg);
#endif

	if (lineWasEnded)
	{
		msg = buffer; // start message with timestamp
	}

	// echo to dedicated console and early console
	Sys_Print(msg);

	// logfile
	if (com_logfile && com_logfile->integer)
	{
		// only open the qconsole.log if the filesystem is in an initialized state
		// also, avoid recursing in the qconsole.log opening (i.e. if fs_debug is on)
		if (!logfile && FS_Initialized() && !opening_qconsole)
		{
			time_t aclock;
			char   timeFt[32];

			opening_qconsole = qtrue;

			logfile = FS_FOpenFileWrite("etconsole.log");

			if (logfile)
			{
				time(&aclock);
				strftime(timeFt, sizeof(timeFt), "%a %b %d %X %Y", localtime(&aclock));
				Com_Printf("logfile opened on %s\n", timeFt);

				if (com_logfile->integer > 1)
				{
					// force it to not buffer so we get valid
					// data even if we are crashing
					FS_ForceFlush(logfile);
				}
			}
			else
			{
				Com_Printf("Opening qconsole.log failed!\n");
				Cvar_SetValue("logfile", 0);
			}

			opening_qconsole = qfalse;
		}

		if (logfile && FS_Initialized())
		{
			FS_Write(msg, strlen(msg), logfile);
		}
	}

	// note lf for next message to avoid several timestamps on a single line
	lineWasEnded = (bufferEnd > 0 && *(--bufferEnd) == '\n') ? qtrue : qfalse;
}

/**
 * @brief A Com_Printf that only shows up if the "developer" cvar is set
 *
 * @param[in] fmt
 */
void QDECL Com_DPrintf(const char *fmt, ...)
{
	va_list argptr;
	char    msg[MAX_PRINT_MSG];

	if (!com_developer || !com_developer->integer)
	{
		return;         // don't confuse non-developers with techie stuff...
	}

	va_start(argptr, fmt);
	Q_vsnprintf(msg, sizeof(msg), fmt, argptr);
	va_end(argptr);

	Com_Printf("%s", msg);
}

/**
 * @brief Leaves the current frame after an error, back to the setjmp in Com_Frame() or Com_Init()
 *
 * @note On 64-bit Windows longjmp unwinds every stack frame in between. The error may come from
 * a game, cgame, ui or renderer library that has been unloaded by now, and Windows ends the
 * process when it can't find the unwind data of its frames. Without a frame address in the
 * jump buffer, longjmp only restores the registers, as on the other platforms.
 */
NORETURN_MSVC static _attribute((noreturn)) void Com_AbortFrame(void)
{
#ifdef _WIN64
	((_JUMP_BUFFER *)&abortframe)->Frame = 0;
#endif
	longjmp(abortframe, -1);
}

/**
 * @brief Both client and server can use this, and it will do the appropriate thing.
 *
 * @param[in] code
 * @param[in] fmt
 */
void QDECL Com_Error(int code, const char *fmt, ...)
{
	va_list    argptr;
	static int lastErrorTime;
	static int errorCount;
	int        currentTime;

	// when we are running automated scripts, make sure we
	// know if anything failed
	if (com_buildScript && com_buildScript->integer)
	{
		code = ERR_FATAL;
	}

	// if we are getting a solid stream of ERR_DROP, do an ERR_FATAL
	currentTime = Sys_Milliseconds();
	if (currentTime - lastErrorTime < 100)
	{
		if (++errorCount > 3)
		{
			code = ERR_FATAL;
		}
	}
	else
	{
		errorCount = 0;
	}
	lastErrorTime = currentTime;

	if (code != ERR_FATAL)
	{
		// make sure we can get at our local stuff
		FS_PureServerSetLoadedPaks("", "");
	}

	if (com_errorEntered)
	{
		char buf[4096];

		va_start(argptr, fmt);
		Q_vsnprintf(buf, sizeof(buf), fmt, argptr);
		va_end(argptr);

		Sys_Error("recursive error '%s' after: %s", buf, com_errorMessage);
	}
	com_errorEntered = qtrue;

	va_start(argptr, fmt);
	Q_vsnprintf(com_errorMessage, sizeof(com_errorMessage), fmt, argptr);
	va_end(argptr);

	if (code != ERR_DISCONNECT)
	{
		Cvar_Set("com_errorMessage", com_errorMessage);
	}

	if (code == ERR_SERVERDISCONNECT)
	{
		CL_Disconnect(qtrue);
		CL_FlushMemory();
		com_errorEntered = qfalse;
		Com_AbortFrame();
	}
	else if (code == ERR_DROP || code == ERR_DISCONNECT)
	{
		Com_Printf("********************\nERROR: %s\n********************\n", com_errorMessage);
		SV_Shutdown(va("Server crashed: %s", com_errorMessage));
		CL_Disconnect(qtrue);
		CL_FlushMemory();
		com_errorEntered = qfalse;
		Com_AbortFrame();
	}
#ifndef DEDICATED
	else if (code == ERR_AUTOUPDATE)
	{
		CL_Disconnect(qtrue);
		CL_FlushMemory();
		com_errorEntered = qfalse;

#ifdef FEATURE_AUTOUPDATE
		if (!Q_stricmpn(com_errorMessage, "Server is full", 14))
		{
			Com_GetAutoUpdate();
		}
		else
#endif // FEATURE_AUTOUPDATE
		{
			Com_AbortFrame();
		}
	}
#endif // DEDICATED
	else
	{
		CL_Shutdown();
		SV_Shutdown(va("Server fatal crashed: %s", com_errorMessage));
	}

	Com_Shutdown(code == ERR_VID_FATAL ? qtrue : qfalse);

	Sys_Error("%s", com_errorMessage);
}

static int com_exitCode;

/**
 * @brief Sets the code the game exits with on a normal quit, for scripts running it
 * @param[in] code
 */
void Com_SetExitCode(int code)
{
	com_exitCode = code;
}

/**
 * @brief Com_ExitCode
 * @return code to exit with on a normal quit
 */
int Com_ExitCode(void)
{
	return com_exitCode;
}

/**
 * @brief Both client and server can use this, and it will do the appropriate thing.
 */
void Com_Quit_f(void)
{
	// don't try to shutdown if we are in a recursive error
	if (!com_errorEntered)
	{
		SV_Shutdown("Server quit");

#ifndef DEDICATED
		CL_ShutdownCGame();
#endif
		CL_Shutdown();
		Com_Shutdown(qfalse);
		FS_Shutdown(qtrue);
	}
	Sys_Quit();
}

/*
============================================================================
COMMAND LINE FUNCTIONS

+ characters separate the commandLine string into multiple console
command lines.

All of these are valid:

quake3 +set test blah +map test
quake3 set test blah+map test
quake3 set test blah + map test
============================================================================
*/

#define MAX_CONSOLE_LINES   32
int  com_numConsoleLines;
char *com_consoleLines[MAX_CONSOLE_LINES];

/**
 * @brief Break it up into multiple console lines
 *
 * @param[in,out] commandLine
 */
void Com_ParseCommandLine(char *commandLine)
{
	int inq = 0;

	com_consoleLines[0] = commandLine;
	com_numConsoleLines = 1;

	while (*commandLine)
	{
		if (*commandLine == '"')
		{
			inq = !inq;
		}
		// look for a + separating character
		// if commandLine came from a file, we might have real line separators
		if (*commandLine == '+' || *commandLine == '\n' || *commandLine == '\r')
		{
			if (com_numConsoleLines == MAX_CONSOLE_LINES)
			{
				return;
			}
			com_consoleLines[com_numConsoleLines] = commandLine + 1;
			com_numConsoleLines++;
			*commandLine = 0;
		}
		commandLine++;
	}
}

/**
 * @brief Com_GetCommandLine
 * @return
 */
char *Com_GetCommandLine(void)
{
	static char commandLine[1024];
	char        *offset;
	int         i = 0, len = 0, charoffset = 0;
	commandLine[0] = '\0';
	offset         = commandLine;
	for (; i < com_numConsoleLines; i++)
	{
		if (!com_consoleLines[i])
		{
			continue;
		}

		len = strlen(com_consoleLines[i]);
		if (len)
		{
			Q_strncpyz(offset, va("+%s", com_consoleLines[i]), 1024 - charoffset);
			len         = len + 1;
			charoffset += len;
			offset     += len;
		}
	}

	return commandLine;
}

/**
 * @brief Check for "safe" on the command line, which will skip loading of wolfconfig.cfg
 */
qboolean Com_SafeMode(void)
{
	int i;

	for (i = 0 ; i < com_numConsoleLines ; i++)
	{
		Cmd_TokenizeString(com_consoleLines[i]);
		if (!Q_stricmp(Cmd_Argv(0), "safe")
		    || !Q_stricmp(Cmd_Argv(0), "cvar_restart"))
		{
			com_consoleLines[i][0] = 0;
			return qtrue;
		}
	}
	return qfalse;
}

/**
 * @brief Searches for command line parameters that are set commands.
 *
 * @details If match is not NULL, only that cvar will be looked for.
 * That is necessary because cddir and basedir need to be set
 * before the filesystem is started, but all other sets shouls
 * be after execing the config and default.
 *
 * @param[in] match
 */
void Com_StartupVariable(const char *match)
{
	int  i;
	char *s;

	for (i = 0 ; i < com_numConsoleLines ; i++)
	{
		Cmd_TokenizeString(com_consoleLines[i]);
		if (Q_stricmp(Cmd_Argv(0), "set"))
		{
			continue;
		}

		s = Cmd_Argv(1);
		if (!match || !strcmp(s, match))
		{
			if (Cvar_Flags(s) & CVAR_NONEXISTENT)
			{
				Cvar_Get(s, Cmd_ArgsFrom(2), CVAR_USER_CREATED);
			}
			else
			{
				Cvar_Set2(s, Cmd_ArgsFrom(2), qfalse);
			}
		}
	}
}

void Com_CommandLineCheck(qboolean (*clb)())
{
	int i;

	for (i = 0 ; i < com_numConsoleLines ; i++)
	{
		Cmd_TokenizeString(com_consoleLines[i]);
		if (!(*clb)())
		{
			continue;
		}
		com_consoleLines[i][0] = 0;
	}
}

/**
 * @brief Adds command line parameters as script statements. Commands are seperated by + signs
 *
 * @return Returns qtrue if any late commands were added, which
 * will keep the demoloop from immediately starting
 */
qboolean Com_AddStartupCommands(void)
{
	int      i;
	qboolean added = qfalse;

	// quote every token, so args with semicolons can work
	for (i = 0 ; i < com_numConsoleLines ; i++)
	{
		if (!com_consoleLines[i] || !com_consoleLines[i][0])
		{
			continue;
		}

		// set commands won't override menu startup
		if (Q_stricmpn(com_consoleLines[i], "set ", 4))
		{
			added = qtrue;
		}
		Cbuf_AddText(com_consoleLines[i]);
		Cbuf_AddText("\n");
	}

	return added;
}

//============================================================================

/**
 * @brief Info_Print - prints key and values of a given String to console
 * @param[in] s
 */
void Info_Print(const char *s)
{
	char key[BIG_INFO_KEY];
	char value[BIG_INFO_STRING];
	char *o;

	if (*s == '\\')
	{
		s++;
	}
	while (*s)
	{
		o = key;
		while (*s && *s != '\\')
		{
			*o++ = *s++;
		}
		*o = 0;

		if (!*s)
		{
			Com_Printf("Info_Print: MISSING VALUE\n");
			return;
		}

		o = value;
		s++;
		while (*s && *s != '\\')
		{
			*o++ = *s++;
		}
		*o = 0;

		if (*s)
		{
			s++;
		}

		Com_Printf("%-24s  %s\n", key, value);
	}
}

/**
 * @brief Com_StringContains
 * @param[in] str1
 * @param[in] str2
 * @param[in] casesensitive
 * @return
 */
char *Com_StringContains(char *str1, char *str2, int casesensitive)
{
	int len, i, j;

	len = strlen(str1) - strlen(str2);
	for (i = 0; i <= len; i++, str1++)
	{
		for (j = 0; str2[j]; j++)
		{
			if (casesensitive)
			{
				if (str1[j] != str2[j])
				{
					break;
				}
			}
			else
			{
				if (toupper(str1[j]) != toupper(str2[j]))
				{
					break;
				}
			}
		}
		if (!str2[j])
		{
			return str1;
		}
	}
	return NULL;
}

/**
 * @brief Com_Filter
 * @param[in] filter
 * @param[in] name
 * @param[in] casesensitive
 * @return
 */
int Com_Filter(char *filter, char *name, int casesensitive)
{
	char buf[MAX_TOKEN_CHARS];
	char *ptr;
	int  i, found;

	while (*filter)
	{
		if (*filter == '*')
		{
			filter++;
			for (i = 0; *filter; i++)
			{
				if (*filter == '*' || *filter == '?')
				{
					break;
				}
				buf[i] = *filter;
				filter++;
			}
			buf[i] = '\0';
			if (strlen(buf))
			{
				ptr = Com_StringContains(name, buf, casesensitive);
				if (!ptr)
				{
					return qfalse;
				}
				name = ptr + strlen(buf);
			}
		}
		else if (*filter == '?')
		{
			filter++;
			name++;
		}
		else if (*filter == '[' && *(filter + 1) == '[')
		{
			filter++;
		}
		else if (*filter == '[')
		{
			filter++;
			found = qfalse;
			while (*filter && !found)
			{
				if (*filter == ']' && *(filter + 1) != ']')
				{
					break;
				}
				if (*(filter + 1) == '-' && *(filter + 2) && (*(filter + 2) != ']' || *(filter + 3) == ']'))
				{
					if (casesensitive)
					{
						if (*name >= *filter && *name <= *(filter + 2))
						{
							found = qtrue;
						}
					}
					else
					{
						if (toupper(*name) >= toupper(*filter) &&
						    toupper(*name) <= toupper(*(filter + 2)))
						{
							found = qtrue;
						}
					}
					filter += 3;
				}
				else
				{
					if (casesensitive)
					{
						if (*filter == *name)
						{
							found = qtrue;
						}
					}
					else
					{
						if (toupper(*filter) == toupper(*name))
						{
							found = qtrue;
						}
					}
					filter++;
				}
			}
			if (!found)
			{
				return qfalse;
			}
			while (*filter)
			{
				if (*filter == ']' && *(filter + 1) != ']')
				{
					break;
				}
				filter++;
			}
			filter++;
			name++;
		}
		else
		{
			if (casesensitive)
			{
				if (*filter != *name)
				{
					return qfalse;
				}
			}
			else
			{
				if (toupper(*filter) != toupper(*name))
				{
					return qfalse;
				}
			}
			filter++;
			name++;
		}
	}
	return qtrue;
}

/**
 * @brief Com_FilterPath
 * @param[in] filter
 * @param[in] name
 * @param[in] casesensitive
 * @return
 */
int Com_FilterPath(const char *filter, const char *name, int casesensitive)
{
	int  i;
	char new_filter[MAX_QPATH];
	char new_name[MAX_QPATH];

	for (i = 0; i < MAX_QPATH - 1 && filter[i]; i++)
	{
		if (filter[i] == '\\' || filter[i] == ':')
		{
			new_filter[i] = '/';
		}
		else
		{
			new_filter[i] = filter[i];
		}
	}

	new_filter[i] = '\0';
	for (i = 0; i < MAX_QPATH - 1 && name[i]; i++)
	{
		if (name[i] == '\\' || name[i] == ':')
		{
			new_name[i] = '/';
		}
		else
		{
			new_name[i] = name[i];
		}
	}
	new_name[i] = '\0';
	return Com_Filter(new_filter, new_name, casesensitive);
}

/**
 * @brief Com_RealTime
 * @param[out] qtime
 * @return 1 on sucess otherwise 0
 */
int Com_RealTime(qtime_t *qtime)
{
	time_t    t;
	struct tm *tms;

	if (!qtime)
	{
		return 0;
	}

	t   = time(NULL);
	tms = localtime(&t);

	if (tms)
	{
		qtime->tm_sec   = tms->tm_sec;
		qtime->tm_min   = tms->tm_min;
		qtime->tm_hour  = tms->tm_hour;
		qtime->tm_mday  = tms->tm_mday;
		qtime->tm_mon   = tms->tm_mon;
		qtime->tm_year  = tms->tm_year;
		qtime->tm_wday  = tms->tm_wday;
		qtime->tm_yday  = tms->tm_yday;
		qtime->tm_isdst = tms->tm_isdst;

		return 1;
	}
	return 0;
}

/**
==============================================================================
                        ZONE MEMORY ALLOCATION

There is never any space between memblocks, and there will never be two
contiguous free memblocks.

The rover can be left pointing at a non-empty block

The zone calls are pretty much only used for small strings and structures,
all big things are allocated on the hunk.
==============================================================================
*/

#define ZONEID  0x1d4a11
#define MINFRAGMENT 64

/**
 * @struct zonedebug_s
 */
typedef struct zonedebug_s
{
	char *label;
	char *file;
	int line;
	int allocSize;
} zonedebug_t;

/**
 * @struct memblock_s
 */
typedef struct memblock_s
{
	size_t size;            ///< including the header and possibly tiny fragments
	int tag;                ///< a tag of 0 is a free block
	struct memblock_s *next, *prev;
	int id;                 ///< should be ZONEID
#ifdef ZONE_DEBUG
	zonedebug_t d;
#endif
} memblock_t;

/**
 * @struct memzone_s
 */
typedef struct
{
	int size;               ///< total bytes malloced, including header
	int used;               ///< total bytes used
	memblock_t blocklist;   ///< start / end cap for linked list
	memblock_t *rover;
} memzone_t;

/// main zone for all "dynamic" memory allocation
static memzone_t *mainzone;
/// We also have a small zone for small allocations that would only
/// fragment the main zone (think of cvar and cmd strings)
static memzone_t *smallzone;
/// zone for all tv server queue memory allocations
static memzone_t *tvzone;

static void Z_CheckHeap(void);

/**
 * @brief Z_ClearZone
 * @param[out] zone
 * @param[in] size
 */
static void Z_ClearZone(memzone_t *zone, int size)
{
	memblock_t *block;

	// set the entire zone to one free block

	zone->blocklist.next = zone->blocklist.prev = block =
		( memblock_t * )((byte *)zone + sizeof(memzone_t));
	zone->blocklist.tag  = 1;   // in use block
	zone->blocklist.id   = 0;
	zone->blocklist.size = 0;
	zone->rover          = block;
	zone->size           = size;
	zone->used           = 0;

	block->prev = block->next = &zone->blocklist;
	block->tag  = 0;        // free block
	block->id   = ZONEID;
	block->size = size - sizeof(memzone_t);
}

/**
 * @brief GetZoneFromTag
 * @param[int] tag
 * return
 */
static memzone_t *GetZoneFromTag(memtag_t tag)
{
	switch (tag)
	{
	case TAG_SMALL:    return smallzone;
	case TAG_TVSERVER: return tvzone;
	default:           return mainzone;
	}
}

/**
 * @brief Z_Free
 * @param[out] ptr
 */
void Z_Free(void *ptr)
{
	memblock_t *block, *other;
	memzone_t  *zone;

	if (!ptr)
	{
		Com_Error(ERR_DROP, "Z_Free: NULL pointer");
	}

	block = ( memblock_t * )((byte *)ptr - sizeof(memblock_t));
	if (block->id != ZONEID)
	{
		Com_Error(ERR_FATAL, "Z_Free: freed a pointer without ZONEID");
	}
	if (block->tag == 0)
	{
		Com_Error(ERR_FATAL, "Z_Free: freed a freed pointer");
	}
	// if static memory
	if (block->tag == TAG_STATIC)
	{
		return;
	}

	// check the memory trash tester
	if (*( int * )((byte *)block + block->size - 4) != ZONEID)
	{
		Com_Error(ERR_FATAL, "Z_Free: memory block wrote past end");
	}

	zone = GetZoneFromTag(block->tag);

	zone->used -= block->size;
	// set the block to something that should cause problems
	// if it is referenced...
	Com_Memset(ptr, 0xaa, block->size - sizeof(*block));

	block->tag = 0;     // mark as free

	other = block->prev;
	if (!other->tag)
	{
		// merge with previous free block
		other->size      += block->size;
		other->next       = block->next;
		other->next->prev = other;
		if (block == zone->rover)
		{
			zone->rover = other;
		}
		block = other;
	}

	zone->rover = block;

	other = block->next;
	if (!other->tag)
	{
		// merge the next free block onto the end
		block->size      += other->size;
		block->next       = other->next;
		block->next->prev = block;
		if (other == zone->rover)
		{
			zone->rover = block;
		}
	}
}

/**
 * @brief Z_FreeTags
 * @param[in] tag
 */
void Z_FreeTags(int tag)
{
	memzone_t *zone;

	zone = GetZoneFromTag(tag);

	// use the rover as our pointer, because
	// Z_Free automatically adjusts it
	zone->rover = zone->blocklist.next;
	do
	{
		if (zone->rover->tag == tag)
		{
			Z_Free(( void * )(zone->rover + 1));
			continue;
		}
		zone->rover = zone->rover->next;
	}
	while (zone->rover != &zone->blocklist);
}

// so we can track a block to find out when it's getting trashed
memblock_t *debugblock;

#ifdef ZONE_DEBUG
/**
 * @brief Z_TagMallocDebug
 * @param[in] size
 * @param[in] tag
 * @param[in] label
 * @param[in] file
 * @param[in] line
 * @return
 */
void *Z_TagMallocDebug(size_t size, int tag, char *label, char *file, int line)
{
	size_t allocSize;
#else
void *Z_TagMalloc(size_t size, int tag)
{
#endif
	size_t     extra;
	memblock_t *start, *rover, *new, *base;
	memzone_t  *zone;

	if (!tag)
	{
		Com_Error(ERR_FATAL, "Z_TagMalloc: tried to use a 0 tag");
	}

	zone = GetZoneFromTag(tag);

#ifdef ZONE_DEBUG
	allocSize = size;
#endif

	// scan through the block list looking for the first free block
	// of sufficient size

	size += sizeof(memblock_t);         // account for size of block header
	size += 4;                          // space for memory trash tester
	size  = PAD(size, sizeof(intptr_t)); // align to 32/64 bit boundary

	base  = rover = zone->rover;
	start = base->prev;

	do
	{
		if (rover == start)
		{
			char *zoneName;

			switch (tag)
			{
			case TAG_SMALL:    zoneName = "small"; break;
			case TAG_TVSERVER: zoneName = "tv";    break;
			default:           zoneName = "main";  break;
			}

#ifdef ZONE_DEBUG
			Z_LogHeap();

			Com_Error(ERR_FATAL, "Z_Malloc: failed on allocation of %zu bytes from the %s zone: %s, line: %d (%s)",
			          size, zoneName, file, line, label);
#else
			Com_Error(ERR_FATAL, "Z_Malloc: failed on allocation of %zu bytes from the %s zone",
			          size, zoneName);
#endif
			return NULL;
		}
		if (rover->tag)
		{
			base = rover = rover->next;
		}
		else
		{
			rover = rover->next;
		}
	}
	while (base->tag || base->size < size);

	// found a block big enough
	extra = base->size - size;
	if (extra > MINFRAGMENT)
	{
		// there will be a free fragment after the allocated block
		new             = ( memblock_t * )((byte *)base + size);
		new->size       = extra;
		new->tag        = 0;    // free block
		new->prev       = base;
		new->id         = ZONEID;
		new->next       = base->next;
		new->next->prev = new;
		base->next      = new;
		base->size      = size;
	}

	base->tag = tag;            // no longer a free block

	zone->rover = base->next;   // next allocation will start looking here
	zone->used += base->size;   //

	base->id = ZONEID;

#ifdef ZONE_DEBUG
	base->d.label     = label;
	base->d.file      = file;
	base->d.line      = line;
	base->d.allocSize = allocSize;
#endif

	// marker for memory trash testing
	*( int * )((byte *)base + base->size - 4) = ZONEID;

	return ( void * )((byte *)base + sizeof(memblock_t));
}

#ifdef ZONE_DEBUG
/**
 * @brief Z_MallocDebug
 * @param[in] size
 * @param[in] label
 * @param[in] file
 * @param[in] line
 * @return
 */
void *Z_MallocDebug(size_t size, char *label, char *file, int line)
{
#else
void *Z_Malloc(size_t size)
{
#endif
	void *buf;

	//Z_CheckHeap();	// DEBUG

#ifdef ZONE_DEBUG
	buf = Z_TagMallocDebug(size, TAG_GENERAL, label, file, line);
#else
	buf = Z_TagMalloc(size, TAG_GENERAL);
#endif
	Com_Memset(buf, 0, size);

	return buf;
}

/**
 * @brief Z_CheckHeap
 */
static void Z_CheckHeap(void)
{
	memblock_t *block;

	for (block = mainzone->blocklist.next ; ; block = block->next)
	{
		if (block->next == &mainzone->blocklist)
		{
			break;          // all blocks have been hit
		}
		if ((byte *)block + block->size != (byte *)block->next)
		{
			Com_Error(ERR_FATAL, "Z_CheckHeap: (mainzone) block size does not touch the next block");
		}
		if (block->next->prev != block)
		{
			Com_Error(ERR_FATAL, "Z_CheckHeap: (mainzone) next block doesn't have proper back link");
		}
		if (!block->tag && !block->next->tag)
		{
			Com_Error(ERR_FATAL, "Z_CheckHeap: (mainzone) two consecutive free blocks");
		}
	}

	if (tvzone)
	{
		for (block = tvzone->blocklist.next; ; block = block->next)
		{
			if (block->next == &tvzone->blocklist)
			{
				break;          // all blocks have been hit
			}
			if ((byte *)block + block->size != (byte *)block->next)
			{
				Com_Error(ERR_FATAL, "Z_CheckHeap: (tvzone) block size does not touch the next block");
			}
			if (block->next->prev != block)
			{
				Com_Error(ERR_FATAL, "Z_CheckHeap: (tvzone) next block doesn't have proper back link");
			}
			if (!block->tag && !block->next->tag)
			{
				Com_Error(ERR_FATAL, "Z_CheckHeap: (tvzone) two consecutive free blocks");
			}
		}
	}
}

/**
 * @brief Z_LogZoneHeap
 * @param zone
 * @param name
 */
void Z_LogZoneHeap(memzone_t *zone, const char *name)
{
#ifdef ZONE_DEBUG
	char dump[32], *ptr;
	int  i, j;
#endif
	memblock_t *block;
	char       buf[4096];
	int        size, allocSize, numBlocks;

	if (!logfile || !FS_Initialized())
	{
		return;
	}
	size = allocSize = numBlocks = 0;
	Com_sprintf(buf, sizeof(buf), "\r\n================\r\n%s log\r\n================\r\n", name);
	FS_Write(buf, strlen(buf), logfile);
	for (block = zone->blocklist.next ; block->next != &zone->blocklist; block = block->next)
	{
		if (block->tag)
		{
#ifdef ZONE_DEBUG
			ptr = ((char *) block) + sizeof(memblock_t);
			j   = 0;
			for (i = 0; i < 20 && i < block->d.allocSize; i++)
			{
				if (ptr[i] >= 32 && ptr[i] < 127)
				{
					dump[j++] = ptr[i];
				}
				else
				{
					dump[j++] = '_';
				}
			}
			dump[j] = '\0';
			Com_sprintf(buf, sizeof(buf), "size = %8d: %s, line: %d (%s) [%s]\r\n", block->d.allocSize, block->d.file, block->d.line, block->d.label, dump);
			FS_Write(buf, strlen(buf), logfile);
			allocSize += block->d.allocSize;
#endif
			size += block->size;
			numBlocks++;
		}
	}
#ifdef ZONE_DEBUG
	// subtract debug memory
	size -= numBlocks * sizeof(zonedebug_t);
#else
	allocSize = numBlocks * sizeof(memblock_t);   // + 32 bit alignment
#endif
	Com_sprintf(buf, sizeof(buf), "%d %s memory in %d blocks\r\n", size, name, numBlocks);
	FS_Write(buf, strlen(buf), logfile);
	Com_sprintf(buf, sizeof(buf), "%d %s memory overhead\r\n", size - allocSize, name);
	FS_Write(buf, strlen(buf), logfile);
}

/**
 * @brief Z_LogHeap
 */
void Z_LogHeap(void)
{
	Z_LogZoneHeap(mainzone, "MAIN");
	Z_LogZoneHeap(smallzone, "SMALL");

	if (tvzone)
	{
		Z_LogZoneHeap(tvzone, "TV");
	}
}

// static mem blocks to reduce a lot of small zone overhead
typedef struct memstatic_s
{
	memblock_t b;
	byte mem[2];
} memstatic_t;

memstatic_t emptystring =
{ { (sizeof(memblock_t) + 2 + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '\0', '\0' } };
memstatic_t numberstring[] =
{
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '0', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '1', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '2', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '3', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '4', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '5', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '6', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '7', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '8', '\0' } },
	{ { (sizeof(memstatic_t) + 3) & ~3u, TAG_STATIC, NULL, NULL, ZONEID }, { '9', '\0' } }
};

/**
 * @brief CopyString

 * @param[in] in
 *
 * @return
 *
 * @note Never write over the memory CopyString returns because
 * memory from a memstatic_t might be returned
 */
char *CopyString(const char *in)
{
	size_t len;
	char   *out;

	if (!in[0])
	{
		return ((char *)&emptystring) + sizeof(memblock_t);
	}
	else if (!in[1])
	{
		if (in[0] >= '0' && in[0] <= '9')
		{
			return ((char *)&numberstring[in[0] - '0']) + sizeof(memblock_t);
		}
	}
	len = strlen(in) + 1;
	out = S_Malloc(len);
	Q_strncpyz(out, in, len);
	return out;
}

/**
==============================================================================
Goals:
    reproducable without history effects -- no out of memory errors on weird map to map changes
    allow restarting of the client without fragmentation
    minimize total pages in use at run time
    minimize total pages needed during load time

  Single block of memory with stack allocators coming from both ends towards the middle.

  One side is designated the temporary memory allocator.

  Temporary memory can be allocated and freed in any order.

  A highwater mark is kept of the most in use at any time.

  When there is no temporary memory allocated, the permanent and temp sides
  can be switched, allowing the already touched temp memory to be used for
  permanent storage.

  Temp memory must never be allocated on two ends at once, or fragmentation
  could occur.

  If we have any in-use temp memory, additional temp allocations must come from
  that side.

  If not, we can choose to make either side the new temp side and push future
  permanent allocations to the other side.  Permanent allocations should be
  kept on the side that has the current greatest wasted highwater mark.

==============================================================================
*/

#define HUNK_MAGIC  0x89537892
#define HUNK_FREE_MAGIC 0x89537893

/**
 * @struct hunkHeader_s
 */
typedef struct
{
	int magic;
	int size;
} hunkHeader_t;

/**
 * @struct hunkUsed_s
 */
typedef struct
{
	int mark;
	int permanent;
	int temp;
	int tempHighwater;
} hunkUsed_t;

/**
 * @struct hunkblock_s
 */
typedef struct hunkblock_s
{
	int size;
	byte printed;
	struct hunkblock_s *next;
	char *label;
	char *file;
	int line;
} hunkblock_t;

static hunkblock_t *hunkblocks;

static hunkUsed_t hunk_low, hunk_high;
static hunkUsed_t *hunk_permanent, *hunk_temp;

static byte *s_hunkData = NULL;
static int  s_hunkTotal;

static int s_zoneTotal;
static int s_smallZoneTotal;
static int s_tvZoneTotal;

/**
 * @brief Com_Meminfo_f
 */
void Com_Meminfo_f(void)
{
	memblock_t *block;
	int        zoneBytes = 0, zoneBlocks = 0;
	int        smallZoneBytes, smallZoneBlocks;
	int        botlibBytes = 0, rendererBytes = 0;
	int        tvZoneBytes = 0, tvZoneBlocks = 0;
	int        unused;

	for (block = mainzone->blocklist.next ; ; block = block->next)
	{
		if (Cmd_Argc() != 1)
		{
			Com_Printf("block:%p    size:%7zu    tag:%3i\n",
			           block, block->size, block->tag);
		}
		if (block->tag)
		{
			zoneBytes += block->size;
			zoneBlocks++;
			if (block->tag == TAG_BOTLIB)
			{
				botlibBytes += block->size;
			}
			else if (block->tag == TAG_RENDERER)
			{
				rendererBytes += block->size;
			}
		}

		if (block->next == &mainzone->blocklist)
		{
			break;          // all blocks have been hit
		}
		if ((byte *)block + block->size != (byte *)block->next)
		{
			Com_Printf("ERROR: block size does not touch the next block\n");
		}
		if (block->next->prev != block)
		{
			Com_Printf("ERROR: next block doesn't have proper back link\n");
		}
		if (!block->tag && !block->next->tag)
		{
			Com_Printf("ERROR: two consecutive free blocks\n");
		}
	}

	smallZoneBytes  = 0;
	smallZoneBlocks = 0;
	for (block = smallzone->blocklist.next ; ; block = block->next)
	{
		if (block->tag)
		{
			smallZoneBytes += block->size;
			smallZoneBlocks++;
		}

		if (block->next == &smallzone->blocklist)
		{
			break;          // all blocks have been hit
		}
	}

	if (tvzone)
	{
		for (block = tvzone->blocklist.next; ; block = block->next)
		{
			if (block->tag)
			{
				tvZoneBytes += block->size;
				tvZoneBlocks++;
			}

			if (block->next == &tvzone->blocklist)
			{
				break;          // all blocks have been hit
			}
		}
	}

	Com_Printf("%9i bytes (%6.2f MB) total hunk\n", s_hunkTotal, s_hunkTotal / Square(1024.f));
	Com_Printf("%9i bytes (%6.2f MB) total zone\n", s_zoneTotal, s_zoneTotal / Square(1024.f));
	Com_Printf("%9i bytes (%6.2f MB) total small zone\n", s_smallZoneTotal, s_smallZoneTotal / Square(1024.f));
	if (tvzone)
	{
		Com_Printf("%9i bytes (%6.2f MB) total tv zone\n", s_tvZoneTotal, s_tvZoneTotal / Square(1024.f));
	}
	Com_Printf("\n");

	Com_Printf("%9i bytes (%6.2f MB) low mark\n", hunk_low.mark, hunk_low.mark / Square(1024.f));
	Com_Printf("%9i bytes (%6.2f MB) low permanent\n", hunk_low.permanent, hunk_low.permanent / Square(1024.f));
	if (hunk_low.temp != hunk_low.permanent)
	{
		Com_Printf("%9i bytes (%6.2f MB) low temp\n", hunk_low.temp, hunk_low.temp / Square(1024.f));
	}
	Com_Printf("%9i bytes (%6.2f MB) low tempHighwater\n", hunk_low.tempHighwater, hunk_low.tempHighwater / Square(1024.f));
	Com_Printf("\n");
	Com_Printf("%9i bytes (%6.2f MB) high mark\n", hunk_high.mark, hunk_high.mark / Square(1024.f));
	Com_Printf("%9i bytes (%6.2f MB) high permanent\n", hunk_high.permanent, hunk_high.permanent / Square(1024.f));
	if (hunk_high.temp != hunk_high.permanent)
	{
		Com_Printf("%9i bytes (%6.2f MB) high temp\n", hunk_high.temp, hunk_high.temp / Square(1024.f));
	}
	Com_Printf("%9i bytes (%6.2f MB) high tempHighwater\n", hunk_high.tempHighwater, hunk_high.tempHighwater / Square(1024.f));
	Com_Printf("\n");
	Com_Printf("%9i bytes (%6.2f MB) total hunk in use\n", hunk_low.permanent + hunk_high.permanent, (hunk_low.permanent + hunk_high.permanent) / Square(1024.f));
	unused = 0;
	if (hunk_low.tempHighwater > hunk_low.permanent)
	{
		unused += hunk_low.tempHighwater - hunk_low.permanent;
	}
	if (hunk_high.tempHighwater > hunk_high.permanent)
	{
		unused += hunk_high.tempHighwater - hunk_high.permanent;
	}
	Com_Printf("%9i bytes (%6.2f MB) unused highwater\n", unused, unused / Square(1024.f));
	Com_Printf("\n");
	Com_Printf("%9i bytes (%6.2f MB) in %i zone blocks\n", zoneBytes, zoneBytes / Square(1024.f), zoneBlocks);
	Com_Printf("        %9i bytes (%6.2f MB) in dynamic botlib\n", botlibBytes, botlibBytes / Square(1024.f));
	Com_Printf("        %9i bytes (%6.2f MB) in dynamic renderer\n", rendererBytes, rendererBytes / Square(1024.f));
	Com_Printf("        %9i bytes (%6.2f MB) in dynamic other\n", zoneBytes - (botlibBytes + rendererBytes), (zoneBytes - (botlibBytes + rendererBytes)) / Square(1024.f));
	Com_Printf("\n");

	Com_Printf("%9i bytes (%6.2f MB) in small Zone memory (%i) blocks\n", smallZoneBytes, smallZoneBytes / Square(1024.f), smallZoneBlocks);
	if (tvzone)
	{
		Com_Printf("%9i bytes (%6.2f MB) in tv Zone memory (%i) blocks\n", tvZoneBytes, tvZoneBytes / Square(1024.f), tvZoneBlocks);
	}
}

/**
 * @brief Touch all known used data to make sure it is paged in
 */
void Com_TouchMemory(void)
{
	int        start, end;
	int        i, j;
	unsigned   sum = 0;
	memblock_t *block;

	Z_CheckHeap();

	start = Sys_Milliseconds();

	j = hunk_low.permanent >> 2;
	for (i = 0 ; i < j ; i += 64)             // only need to touch each page
	{
		sum += ((int *)s_hunkData)[i];
	}

	i = (s_hunkTotal - hunk_high.permanent) >> 2;
	j = hunk_high.permanent >> 2;
	for (  ; i < j ; i += 64)             // only need to touch each page
	{
		sum += ((int *)s_hunkData)[i];
	}

	for (block = mainzone->blocklist.next ; ; block = block->next)
	{
		if (block->tag)
		{
			j = block->size >> 2;
			for (i = 0 ; i < j ; i += 64)                 // only need to touch each page
			{
				sum += ((int *)block)[i];
			}
		}
		if (block->next == &mainzone->blocklist)
		{
			break;          // all blocks have been hit
		}
	}

	if (tvzone)
	{
		for (block = tvzone->blocklist.next; ; block = block->next)
		{
			if (block->tag)
			{
				j = block->size >> 2;
				for (i = 0; i < j; i += 64)                 // only need to touch each page
				{
					sum += ((int *)block)[i];
				}
			}
			if (block->next == &tvzone->blocklist)
			{
				break;          // all blocks have been hit
			}
		}
	}

	end = Sys_Milliseconds();

	Com_Printf("Com_TouchMemory: %i msec %i \n", end - start, sum);
}

/**
 * @brief Com_InitSmallZoneMemory
 */
void Com_InitSmallZoneMemory(void)
{
	s_smallZoneTotal = 512 * 1024;
	smallzone        = calloc(s_smallZoneTotal, 1);
	if (!smallzone)
	{
		Com_Error(ERR_FATAL, "Small zone data failed to allocate %1.1f megs", (double)s_smallZoneTotal / (1024 * 1024));
	}
	Z_ClearZone(smallzone, s_smallZoneTotal);
}

/**
 * @brief Com_InitZoneMemory
 */
void Com_InitZoneMemory(void)
{
	cvar_t *cv;

	// Please note: com_zoneMegs can only be set on the command line, and
	// not in etconfig.cfg or Com_StartupVariable, as they haven't been
	// executed by this point. It's a chicken and egg problem. We need the
	// memory manager configured to handle those places where you would
	// configure the memory manager.

	// allocate the random block zone
	cv = Cvar_Get("com_zoneMegs", DEF_COMZONEMEGS_S, CVAR_LATCH | CVAR_ARCHIVE);

	Com_Printf("Zone megs: %d\n", cv->integer);
	if (cv->integer < DEF_COMZONEMEGS)
	{
		Cvar_Set("com_zoneMegs", DEF_COMZONEMEGS_S);
		s_zoneTotal = 1024 * 1024 * DEF_COMZONEMEGS;
	}
	else
	{
		s_zoneTotal = 1024 * 1024 * cv->integer;
	}

	mainzone = calloc(s_zoneTotal, 1);
	if (!mainzone)
	{
		Com_Error(ERR_FATAL, "Zone data failed to allocate %i megs", s_zoneTotal / (1024 * 1024));
	}
	Z_ClearZone(mainzone, s_zoneTotal);
}

#ifdef DEDICATED

/**
 * @brief Com_InitTVZoneMemory tv server queue memory zone
 */
void Com_InitTVZoneMemory(void)
{
	cvar_t *cv;

	cv = Cvar_Get("sv_etltv_delay", "0", 0);

	// no delay means no queue memory zone needed
	if (!cv->integer)
	{
		return;
	}

	cv = Cvar_Get("sv_etltv_zoneMegs", DEF_TVZONEMEGS_S, 0);

	Com_Printf("TV Zone megs: %d\n", cv->integer);
	if (cv->integer < DEF_TVZONEMEGS)
	{
		Cvar_Set("sv_etltv_zoneMegs", DEF_TVZONEMEGS_S);
		s_tvZoneTotal = 1024 * 1024 * DEF_TVZONEMEGS;
	}
	else
	{
		s_tvZoneTotal = 1024 * 1024 * cv->integer;
	}

	tvzone = calloc(s_tvZoneTotal, 1);
	if (!tvzone)
	{
		Com_Error(ERR_FATAL, "TV Zone data failed to allocate %i megs", s_tvZoneTotal / (1024 * 1024));
	}

	Z_ClearZone(tvzone, s_tvZoneTotal);
}

#endif

/**
 * @brief Hunk_Log
 */
void Hunk_Log(void)
{
	hunkblock_t *block;
	char        buf[4096];
	int         size, numBlocks;

	if (!logfile || !FS_Initialized())
	{
		return;
	}
	size      = 0;
	numBlocks = 0;
	Com_sprintf(buf, sizeof(buf), "\r\n================\r\nHunk log\r\n================\r\n");
	FS_Write(buf, strlen(buf), logfile);
	for (block = hunkblocks ; block; block = block->next)
	{
#ifdef HUNK_DEBUG
		Com_sprintf(buf, sizeof(buf), "size = %8d: %s, line: %d (%s)\r\n", block->size, block->file, block->line, block->label);
		FS_Write(buf, strlen(buf), logfile);
#endif
		size += block->size;
		numBlocks++;
	}
	Com_sprintf(buf, sizeof(buf), "%d Hunk memory\r\n", size);
	FS_Write(buf, strlen(buf), logfile);
	Com_sprintf(buf, sizeof(buf), "%d hunk blocks\r\n", numBlocks);
	FS_Write(buf, strlen(buf), logfile);
}

/**
 * @brief Hunk_SmallLog
 */
void Hunk_SmallLog(void)
{
	hunkblock_t *block, *block2;
	char        buf[4096];
	int         size, numBlocks;
#ifdef HUNK_DEBUG
	int locsize;
#endif

	if (!logfile || !FS_Initialized())
	{
		return;
	}
	for (block = hunkblocks ; block; block = block->next)
	{
		block->printed = qfalse;
	}
	size      = 0;
	numBlocks = 0;
	Com_sprintf(buf, sizeof(buf), "\r\n================\r\nHunk Small log\r\n================\r\n");
	FS_Write(buf, strlen(buf), logfile);
	for (block = hunkblocks; block; block = block->next)
	{
		if (block->printed)
		{
			continue;
		}
#ifdef HUNK_DEBUG
		locsize = block->size;
#endif
		for (block2 = block->next; block2; block2 = block2->next)
		{
			if (block->line != block2->line)
			{
				continue;
			}
			if (Q_stricmp(block->file, block2->file))
			{
				continue;
			}
			size += block2->size;
#ifdef HUNK_DEBUG
			locsize += block2->size;
#endif
			block2->printed = qtrue;
		}
#ifdef HUNK_DEBUG
		Com_sprintf(buf, sizeof(buf), "size = %8d (%6.2f MB / %6.2f MB): %s, line: %d (%s)\r\n", locsize, locsize / Square(1024.f), (size + block->size) / Square(1024.f), block->file, block->line, block->label);
		FS_Write(buf, strlen(buf), logfile);
#endif
		size += block->size;
		numBlocks++;
	}
	Com_sprintf(buf, sizeof(buf), "%d Hunk memory\r\n", size);
	FS_Write(buf, strlen(buf), logfile);
	Com_sprintf(buf, sizeof(buf), "%d hunk blocks\r\n", numBlocks);
	FS_Write(buf, strlen(buf), logfile);
}

/**
 * @brief Com_InitHunkMemory
 */
void Com_InitHunkMemory(void)
{
	cvar_t *cv;
	int    nMinAlloc;
	char   *pMsg = NULL;

	// make sure the file system has allocated and "not" freed any temp blocks
	// this allows the config and product id files ( journal files too ) to be loaded
	// by the file system without redunant routines in the file system utilizing different
	// memory systems
	if (FS_LoadStack() != 0)
	{
		Com_Error(ERR_FATAL, "Com_InitHunkMemory: Hunk initialization failed. File system load stack not zero");
	}

	// allocate the stack based hunk allocator
	cv = Cvar_Get("com_hunkMegs", DEF_COMHUNKMEGS_S, CVAR_LATCH | CVAR_ARCHIVE);
	Cvar_SetDescription(cv, "The size of the hunk memory segment");

	// if we are not dedicated min allocation is 56, otherwise min is 1
	if (com_dedicated && com_dedicated->integer)
	{
		nMinAlloc = MIN_DEDICATED_COMHUNKMEGS;
		pMsg      = "Minimum com_hunkMegs for a dedicated server is %i, allocating %i megs.\n";
	}
	else
	{
		nMinAlloc = MIN_COMHUNKMEGS;
		pMsg      = "Minimum com_hunkMegs is %i, allocating %i megs.\n";
	}

	if (cv->integer < nMinAlloc)
	{
		s_hunkTotal = 1024 * 1024 * nMinAlloc;
		Cvar_SetValue("com_hunkMegs", nMinAlloc);
		Com_Printf(pMsg, nMinAlloc, s_hunkTotal / (1024 * 1024));
	}
	else
	{
		s_hunkTotal = cv->integer * 1024 * 1024;
	}

	s_hunkData = calloc(s_hunkTotal + 31, 1);
	if (!s_hunkData)
	{
		Com_Error(ERR_FATAL, "Com_InitHunkMemory: Hunk data failed to allocate %i megs", s_hunkTotal / (1024 * 1024));
	}
	// cacheline align
	s_hunkData = ( byte * )(((intptr_t)s_hunkData + 31) & ~31);
	Hunk_Clear();

	Cmd_AddCommand("meminfo", Com_Meminfo_f, "Displays info about used memory.");
#ifdef ZONE_DEBUG
	Cmd_AddCommand("zonelog", Z_LogHeap, "Writes zone memory info into logfile.");
#endif
#ifdef HUNK_DEBUG
	Cmd_AddCommand("hunklog", Hunk_Log, "Writes hunk memory info into logfile.");
	Cmd_AddCommand("hunksmalllog", Hunk_SmallLog, "Writes small hunk memory info into logfile.");
#endif
}

/**
 * @brief Hunk_MemoryRemaining
 * @return
 */
int Hunk_MemoryRemaining(void)
{
	int low  = hunk_low.permanent > hunk_low.temp ? hunk_low.permanent : hunk_low.temp;
	int high = hunk_high.permanent > hunk_high.temp ? hunk_high.permanent : hunk_high.temp;

	return s_hunkTotal - (low + high);
}

/**
 * @brief The server calls this after the level and game VM have been loaded
 */
void Hunk_SetMark(void)
{
	hunk_low.mark  = hunk_low.permanent;
	hunk_high.mark = hunk_high.permanent;
}

/**
 * @brief The client calls this before starting a vid_restart or snd_restart
 */
void Hunk_ClearToMark(void)
{
	hunk_low.permanent  = hunk_low.temp = hunk_low.mark;
	hunk_high.permanent = hunk_high.temp = hunk_high.mark;
}

/**
 * @brief Hunk_CheckMark
 * @return
 */
qboolean Hunk_CheckMark(void)
{
	if (hunk_low.mark || hunk_high.mark)
	{
		return qtrue;
	}
	return qfalse;
}

void CL_ShutdownUI(void);
void SV_ShutdownGameProgs(void);

/**
 * @brief The server calls this before shutting down or loading a new map
 */
void Hunk_Clear(void)
{
#ifndef DEDICATED
	CL_ShutdownCGame();
	CL_ShutdownUI();
#endif

	SV_ShutdownGameProgs();

#ifndef DEDICATED
	CIN_CloseAllVideos();
#endif

	hunk_low.mark          = 0;
	hunk_low.permanent     = 0;
	hunk_low.temp          = 0;
	hunk_low.tempHighwater = 0;

	hunk_high.mark          = 0;
	hunk_high.permanent     = 0;
	hunk_high.temp          = 0;
	hunk_high.tempHighwater = 0;

	hunk_permanent = &hunk_low;
	hunk_temp      = &hunk_high;

	Cvar_Set("com_hunkused", va("%i", hunk_low.permanent + hunk_high.permanent));
	com_hunkusedvalue = hunk_low.permanent + hunk_high.permanent;

	Com_Printf("Hunk_Clear: reset the hunk ok\n");
	VM_Clear();
#ifdef HUNK_DEBUG
	hunkblocks = NULL;
#endif
}

/**
 * @brief Hunk_SwapBanks
 */
static void Hunk_SwapBanks(void)
{
	hunkUsed_t *swap;

	// can't swap banks if there is any temp already allocated
	if (hunk_temp->temp != hunk_temp->permanent)
	{
		return;
	}

	// if we have a larger highwater mark on this side, start making
	// our permanent allocations here and use the other side for temp
	if (hunk_temp->tempHighwater - hunk_temp->permanent >
	    hunk_permanent->tempHighwater - hunk_permanent->permanent)
	{
		swap           = hunk_temp;
		hunk_temp      = hunk_permanent;
		hunk_permanent = swap;
	}
}

#ifdef HUNK_DEBUG
/**
 * @brief Allocate permanent (until the hunk is cleared) memory
 * @param[in] size
 * @param preference - unused
 * @param[in] label
 * @param[in] file
 * @param[in] line
 * @return
 */
void *Hunk_AllocDebug(size_t size, ha_pref preference, char *label, char *file, int line)
{
#else
void *Hunk_Alloc(size_t size, ha_pref preference)
{
#endif
	void *buf;

	if (s_hunkData == NULL)
	{
		Com_Error(ERR_FATAL, "Hunk_Alloc: Hunk memory system not initialized");
	}

	Hunk_SwapBanks();

#ifdef HUNK_DEBUG
	size += sizeof(hunkblock_t);
#endif

	// round to cache line
	size = (size + 31) & ~31u;

	if (hunk_low.temp + hunk_high.temp + size > s_hunkTotal)
	{
#ifdef HUNK_DEBUG
		Hunk_Log();
		Hunk_SmallLog();
#endif
		Com_Error(ERR_DROP, "Hunk_Alloc failed on %zu", size);
	}

	if (hunk_permanent == &hunk_low)
	{
		buf                        = ( void * )(s_hunkData + hunk_permanent->permanent);
		hunk_permanent->permanent += size;
	}
	else
	{
		hunk_permanent->permanent += size;
		buf                        = ( void * )(s_hunkData + s_hunkTotal - hunk_permanent->permanent);
	}

	hunk_permanent->temp = hunk_permanent->permanent;

	Com_Memset(buf, 0, size);

#ifdef HUNK_DEBUG
	{
		hunkblock_t *block;

		block        = (hunkblock_t *) buf;
		block->size  = size - sizeof(hunkblock_t);
		block->file  = file;
		block->label = label;
		block->line  = line;
		block->next  = hunkblocks;
		hunkblocks   = block;
		buf          = ((byte *) buf) + sizeof(hunkblock_t);
	}
#endif
	// Ridah, update the com_hunkused cvar in increments, so we don't update it too often, since this cvar call isn't very efficent
	if ((hunk_low.permanent + hunk_high.permanent) > com_hunkused->integer + 2500)
	{
		Cvar_Set("com_hunkused", va("%i", hunk_low.permanent + hunk_high.permanent));
	}
	com_hunkusedvalue = hunk_low.permanent + hunk_high.permanent;

	return buf;
}

/**
 * @brief This is used by the file loading system.
 * Multiple files can be loaded in temporary memory.
 * When the files-in-use count reaches zero, all temp memory will be deleted
 * @param size
 * @return
 */
void *Hunk_AllocateTempMemory(size_t size)
{
	void         *buf;
	hunkHeader_t *hdr;

	// return a Z_Malloc'd block if the hunk has not been initialized
	// this allows the config and product id files ( journal files too ) to be loaded
	// by the file system without redundant routines in the file system utilizing different
	// memory systems
	if (s_hunkData == NULL)
	{
		return Z_Malloc(size);
	}

	Hunk_SwapBanks();

	size = PAD(size, sizeof(intptr_t)) + sizeof(hunkHeader_t);

	if (hunk_temp->temp + hunk_permanent->permanent + size > s_hunkTotal)
	{
		Com_Error(ERR_DROP, "Hunk_AllocateTempMemory: failed on %zu", size);
	}

	if (hunk_temp == &hunk_low)
	{
		buf              = ( void * )(s_hunkData + hunk_temp->temp);
		hunk_temp->temp += size;
	}
	else
	{
		hunk_temp->temp += size;
		buf              = ( void * )(s_hunkData + s_hunkTotal - hunk_temp->temp);
	}

	if (hunk_temp->temp > hunk_temp->tempHighwater)
	{
		hunk_temp->tempHighwater = hunk_temp->temp;
	}

	hdr = (hunkHeader_t *)buf;
	buf = ( void * )(hdr + 1);

	hdr->magic = HUNK_MAGIC;
	hdr->size  = size;

	// don't bother clearing, because we are going to load a file over it
	return buf;
}

/**
 * @brief Hunk_FreeTempMemory
 * @param[out] buf
 */
void Hunk_FreeTempMemory(void *buf)
{
	hunkHeader_t *hdr;

	// free with Z_Free if the hunk has not been initialized
	// this allows the config and product id files ( journal files too ) to be loaded
	// by the file system without redunant routines in the file system utilizing different
	// memory systems
	if (s_hunkData == NULL)
	{
		Z_Free(buf);
		return;
	}

	hdr = ((hunkHeader_t *)buf) - 1;
	if (hdr->magic != HUNK_MAGIC)
	{
		Com_Error(ERR_FATAL, "Hunk_FreeTempMemory: bad magic");
	}

	hdr->magic = HUNK_FREE_MAGIC;

	// this only works if the files are freed in stack order,
	// otherwise the memory will stay around until Hunk_ClearTempMemory
	if (hunk_temp == &hunk_low)
	{
		if (hdr == ( void * )(s_hunkData + hunk_temp->temp - hdr->size))
		{
			hunk_temp->temp -= hdr->size;
		}
		else
		{
			Com_Printf(S_COLOR_YELLOW "Hunk_FreeTempMemory: not the final block\n");
		}
	}
	else
	{
		if (hdr == ( void * )(s_hunkData + s_hunkTotal - hunk_temp->temp))
		{
			hunk_temp->temp -= hdr->size;
		}
		else
		{
			Com_Printf(S_COLOR_YELLOW "Hunk_FreeTempMemory: not the final block\n");
		}
	}
}

/**
 * @brief The temp space is no longer needed.
 *
 * @details If we have left more touched but unused memory on this side,
 * have future permanent allocs use this side.
 */
void Hunk_ClearTempMemory(void)
{
	if (s_hunkData != NULL)
	{
		hunk_temp->temp = hunk_temp->permanent;
	}
}

/**
===================================================================
EVENTS AND JOURNALING

In addition to these events, .cfg files are also copied to the
journaled file
===================================================================
*/

#define MAX_PUSHED_EVENTS               1024
static int        com_pushedEventsHead = 0;
static int        com_pushedEventsTail = 0;
static sysEvent_t com_pushedEvents[MAX_PUSHED_EVENTS];

/**
 * @brief Com_InitJournaling
 */
void Com_InitJournaling(void)
{
	Com_StartupVariable("journal");
	com_journal = Cvar_Get("journal", "0", CVAR_INIT);
	if (!com_journal->integer)
	{
		return;
	}

	if (com_journal->integer == 1)
	{
		Com_Printf("Journaling events\n");
		com_journalFile     = FS_FOpenFileWrite("journal.dat");
		com_journalDataFile = FS_FOpenFileWrite("journaldata.dat");
	}
	else if (com_journal->integer == 2)
	{
		Com_Printf("Replaying journaled events\n");
		FS_FOpenFileRead("journal.dat", &com_journalFile, qtrue);
		FS_FOpenFileRead("journaldata.dat", &com_journalDataFile, qtrue);
	}

	if (!com_journalFile || !com_journalDataFile)
	{
		Cvar_Set("com_journal", "0");
		com_journalFile     = 0;
		com_journalDataFile = 0;
		Com_Printf("Couldn't open journal files\n");
	}
}

/**
========================================================================
EVENT LOOP
========================================================================
*/

#define MAX_QUEUED_EVENTS  256
#define MASK_QUEUED_EVENTS (MAX_QUEUED_EVENTS - 1)

static sysEvent_t eventQueue[MAX_QUEUED_EVENTS];
// keep in mind: both event vars are never reset
static int eventHead = 0;
static int eventTail = 0;

/**
 * @brief A time of 0 will get the current time
 *        Ptr should either be null, or point to a block of data that can
 *        be freed by the game later.
 * @param[in] time
 * @param[in] type
 * @param[in] value
 * @param[in] value2
 * @param[in] ptrLength
 * @param[in] ptr
 */
void Com_QueueEvent(int64_t time, sysEventType_t type, int value, int value2, int ptrLength, void *ptr)
{
	sysEvent_t *ev = &eventQueue[eventHead & MASK_QUEUED_EVENTS];

	if (eventHead - eventTail >= MAX_QUEUED_EVENTS)
	{
		Com_DPrintf("Com_QueueEvent: event type [%i] overflow\n", type);
		// we are discarding an event, but don't leak memory
		if (ev->evPtr)
		{
			Z_Free(ev->evPtr);
		}
		eventTail++;
	}

	eventHead++;

	if (time == 0)
	{
		time = Sys_Milliseconds();
	}

	ev->evTime      = time;
	ev->evType      = type;
	ev->evValue     = value;
	ev->evValue2    = value2;
	ev->evPtrLength = ptrLength;
	ev->evPtr       = ptr;
}

/**
 * @brief Com_GetSystemEvent
 * @return
 */
sysEvent_t Com_GetSystemEvent(void)
{
	sysEvent_t ev;
	char       *s;

	// return if we have data
	if (eventHead > eventTail)
	{
		eventTail++;
		return eventQueue[(eventTail - 1) & MASK_QUEUED_EVENTS];
	}

#ifdef USE_WINDOWS_CONSOLE
	// pump the message loop
	Sys_PumpConsoleEvents();
#endif

	// check for console commands
	s = Sys_ConsoleInput();
	if (s)
	{
		char *b;
		int  len;

		len = strlen(s) + 1;
		b   = Z_Malloc(len);

		Q_strncpyz(b, s, len);
		Com_QueueEvent(0, SE_CONSOLE, 0, 0, len, b);
	}

	// return if we have data
	if (eventHead > eventTail)
	{
		eventTail++;
		return eventQueue[(eventTail - 1) & MASK_QUEUED_EVENTS];
	}

	// create an empty event to return
	Com_Memset(&ev, 0, sizeof(ev));
	ev.evTime = Sys_Microseconds();

	return ev;
}

/**
 * @brief Com_GetRealEvent
 * @return
 */
sysEvent_t  Com_GetRealEvent(void)
{
	int        r;
	sysEvent_t ev;

	// either get an event from the system or the journal file
	if (com_journal->integer == 2)
	{
		r = FS_Read(&ev, sizeof(ev), com_journalFile);
		if (r != sizeof(ev))
		{
			Com_Error(ERR_FATAL, "Com_GetRealEvent: Error reading from journal file");
		}
		if (ev.evPtrLength)
		{
			ev.evPtr = Z_Malloc(ev.evPtrLength);
			r        = FS_Read(ev.evPtr, ev.evPtrLength, com_journalFile);
			if (r != ev.evPtrLength)
			{
				Com_Error(ERR_FATAL, "Com_GetRealEvent: Error reading from journal file");
			}
		}
	}
	else
	{
		ev = Com_GetSystemEvent();

		// write the journal value out if needed
		if (com_journal->integer == 1)
		{
			r = FS_Write(&ev, sizeof(ev), com_journalFile);
			if (r != sizeof(ev))
			{
				Com_Error(ERR_FATAL, "Com_GetRealEvent: Error writing to journal file");
			}
			if (ev.evPtrLength)
			{
				r = FS_Write(ev.evPtr, ev.evPtrLength, com_journalFile);
				if (r != ev.evPtrLength)
				{
					Com_Error(ERR_FATAL, "Com_GetRealEvent: Error writing to journal file");
				}
			}
		}
	}

	return ev;
}

/**
 * @brief Com_InitPushEvent
 */
void Com_InitPushEvent(void)
{
	// clear the static buffer array
	// this requires SE_NONE to be accepted as a valid but NOP event
	Com_Memset(com_pushedEvents, 0, sizeof(com_pushedEvents));
	// reset counters while we are at it
	// beware: GetEvent might still return an SE_NONE from the buffer
	com_pushedEventsHead = 0;
	com_pushedEventsTail = 0;
}

/**
 * @brief Com_PushEvent
 * @param[in] event
 */
void Com_PushEvent(sysEvent_t *event)
{
	sysEvent_t *ev            = &com_pushedEvents[com_pushedEventsHead & (MAX_PUSHED_EVENTS - 1)];
	static int printedWarning = 0;

	if (com_pushedEventsHead - com_pushedEventsTail >= MAX_PUSHED_EVENTS)
	{

		// don't print the warning constantly, or it can give time for more...
		if (!printedWarning)
		{
			printedWarning = qtrue;
			Com_Printf("WARNING: Com_PushEvent overflow\n");
		}

		if (ev->evPtr)
		{
			Z_Free(ev->evPtr);
		}
		com_pushedEventsTail++;
	}
	else
	{
		printedWarning = qfalse;
	}

	*ev = *event;
	com_pushedEventsHead++;
}

/**
 * @brief Com_GetEvent
 * @return
 */
sysEvent_t Com_GetEvent(void)
{
	if (com_pushedEventsHead > com_pushedEventsTail)
	{
		com_pushedEventsTail++;
		return com_pushedEvents[(com_pushedEventsTail - 1) & (MAX_PUSHED_EVENTS - 1)];
	}
	return Com_GetRealEvent();
}

/**
 * @brief Com_RunAndTimeServerPacket
 * @param[in] evFrom
 * @param[in] buf
 */
void Com_RunAndTimeServerPacket(const netadr_t *evFrom, msg_t *buf)
{
	int t1 = 0;

	if (com_speeds->integer)
	{
		t1 = Sys_Milliseconds();
	}

	SV_PacketEvent(evFrom, buf);

	if (com_speeds->integer)
	{
		int msec = Sys_Milliseconds() - t1;

		if (com_speeds->integer == 3)
		{
			Com_Printf("SV_PacketEvent time: %i\n", msec);
		}
	}
}

#ifndef DEDICATED
extern qboolean consoleButtonWasPressed;
#endif

/**
 * @brief Com_EventLoop
 * @return Last event time
 */
int64_t Com_EventLoop(void)
{
	sysEvent_t ev;
	netadr_t   evFrom;
	byte       bufData[MAX_MSGLEN];
	msg_t      buf;

	MSG_Init(&buf, bufData, sizeof(bufData));

	while (1)
	{
		ev = Com_GetEvent();

		// if no more events are available
		if (ev.evType == SE_NONE)
		{
			// manually send packet events for the loopback channel
			while (NET_GetLoopPacket(NS_CLIENT, &evFrom, &buf))
			{
				CL_PacketEvent(&evFrom, &buf);
			}

			while (NET_GetLoopPacket(NS_SERVER, &evFrom, &buf))
			{
				// if the server just shut down, flush the events
				if (com_sv_running->integer)
				{
					Com_RunAndTimeServerPacket(&evFrom, &buf);
				}
			}

			return ev.evTime;
		}

		switch (ev.evType)
		{
		case SE_NONE:
			break;
		case SE_KEY:
			CL_KeyEvent(ev.evValue, ev.evValue2, ev.evTime);
			break;
		case SE_CHAR:
#ifndef DEDICATED
			// we just pressed the console button,
			// so ignore this event
			// this prevents chars appearing at console input
			// when you just opened it
			if (consoleButtonWasPressed)
			{
				consoleButtonWasPressed = qfalse;
				break;
			}
#endif
			CL_CharEvent(ev.evValue);
			break;
		case SE_MOUSE:
			CL_MouseEvent(ev.evValue, ev.evValue2, ev.evTime);
			break;
		case SE_JOYSTICK_AXIS:
			CL_JoystickEvent(ev.evValue, ev.evValue2, ev.evTime);
			break;
		case SE_CONSOLE:
			Cbuf_AddText((char *)ev.evPtr);
			Cbuf_AddText("\n");
			break;
		default:
			Com_Error(ERR_FATAL, "Com_EventLoop: bad event type %i", ev.evType);
		}

		// free any block data
		if (ev.evPtr)
		{
			Z_Free(ev.evPtr);
		}
	}
}

/**
 * @brief Can be used for profiling, but will be journaled accurately - see com_journal
 *        Com_Milliseconds also processes system events
 *
 * @return Sys_Milliseconds (finally)
 */
int Com_Milliseconds(void)
{
	return Com_Microseconds() / 1000;
}

/**
 * @brief Com_Microseconds
 * @return Sys_Microseconds
 */
int64_t Com_Microseconds(void)
{
	sysEvent_t ev;

	// get events and push them until we get a null event with the current time
	do
	{
		ev = Com_GetRealEvent();
		if (ev.evType != SE_NONE)
		{
			Com_PushEvent(&ev);
		}
	}
	while (ev.evType != SE_NONE);

	return ev.evTime;
}

//============================================================================

/**
 * @brief Just throw a fatal error to test error shutdown procedures
 */
NORETURN_MSVC static void _attribute((noreturn)) Com_Error_f(void)
{
	if (Cmd_Argc() > 1)
	{
		Com_Error(ERR_DROP, "Testing drop error");
	}
	else
	{
		Com_Error(ERR_FATAL, "Testing fatal error");
	}
}

/**
 * @brief Just freeze in place for a given number of seconds to test
 * error recovery
 */
static void Com_Freeze_f(void)
{
	float s;
	int   start, now;

	if (Cmd_Argc() != 2)
	{
		Com_Printf("freeze <seconds>\n");
		return;
	}
	s = Q_atof(Cmd_Argv(1));

	start = Com_Milliseconds();

	while (1)
	{
		now = Com_Milliseconds();
		if ((now - start) * 0.001f > s)
		{
			break;
		}
	}
}

/**
 * @brief A way to force a bus error for development reasons
 */
static void Com_Crash_f(void)
{
	*( volatile int * ) 0 = 0x12345678;
}

/**
 * @brief sets recommended values
 */
void Com_SetRecommended()
{
	Cbuf_AddText("exec preset_high.cfg\n");
	Cvar_Set("ui_glPreset", "0");
	Cvar_Set("com_recommended", "0");
}

/**
 * @brief Checks if profile.pid is valid
 * @return qtrue if valid, otherwise qfalse if invalid(!)
 */
qboolean Com_CheckProfile(void)
{
	fileHandle_t f;
	char         f_data[32];
	int          f_pid;

	// let user override this
	if (com_ignorecrash->integer)
	{
		return qtrue;
	}

	if (FS_FOpenFileRead(com_pidfile->string, &f, qtrue) <= 0)
	{
		// no profile found, we're ok
		return qtrue;
	}

	if (FS_Read(&f_data, sizeof(f_data) - 1, f) < 0)
	{
		// b0rk3d!
		FS_FCloseFile(f);
		// try to delete corrupted pid file
		FS_Delete(com_pidfile->string);
		return qfalse;
	}

	f_pid = Q_atoi(f_data);
	if (f_pid != com_pid->integer)
	{
		// pid doesn't match
		FS_FCloseFile(f);
		return qfalse;
	}

	// we're all ok
	FS_FCloseFile(f);
	return qtrue;
}

// from files.c
extern char fs_gamedir[MAX_OSPATH];
char        last_fs_gamedir[MAX_OSPATH];
char        last_profile_path[MAX_OSPATH];

/**
 * @brief Track profile changes, delete old pid file if we change fs_game(dir)
 * Hackish, we fiddle with fs_gamedir to make FS_* calls work "right"
 * @param profile_path
 */
void Com_TrackProfile(const char *profile_path)
{
	char temp_fs_gamedir[MAX_OSPATH];

	// have we changed fs_game(dir)?
	if (strcmp(last_fs_gamedir, fs_gamedir))
	{
		if (strlen(last_fs_gamedir) && strlen(last_profile_path))
		{
			// save current fs_gamedir
			Q_strncpyz(temp_fs_gamedir, fs_gamedir, sizeof(temp_fs_gamedir));
			// set fs_gamedir temporarily to make FS_* stuff work "right"
			Q_strncpyz(fs_gamedir, last_fs_gamedir, sizeof(fs_gamedir));
			if (FS_FileExists(last_profile_path))
			{
				Com_Printf("Com_TrackProfile: Deleting old pid file [%s] [%s]\n", fs_gamedir, last_profile_path);
				FS_Delete(last_profile_path);
			}
			// restore current fs_gamedir
			Q_strncpyz(fs_gamedir, temp_fs_gamedir, sizeof(fs_gamedir));
		}
		// and save current vars for future reference
		Q_strncpyz(last_fs_gamedir, fs_gamedir, sizeof(last_fs_gamedir));
		Q_strncpyz(last_profile_path, profile_path, sizeof(last_profile_path));
	}
}

#if idppc
/**
 * @brief Com_DetectAltivec
 */
static void Com_DetectAltivec(void)
{
	// Only detect if user hasn't forcibly disabled it.
	if (com_altivec->integer)
	{
		static qboolean altivec  = qfalse;
		static qboolean detected = qfalse;
		if (!detected)
		{
#ifndef DEDICATED
			altivec = SDL_HasAltiVec();
#endif
			detected = qtrue;
		}

		if (!altivec)
		{
			Cvar_Set("com_altivec", "0");    // we don't have it! Disable support!
		}
	}
}
#endif

/**
 * @brief Com_Init
 * @param[in] commandLine
 */
void Com_Init(char *commandLine)
{
	// gcc warning: variable `safeMode' might be clobbered by `longjmp' or `vfork'
	volatile qboolean safeMode = qtrue;
	int               qport;
	qboolean          test;

	Com_Printf(S_COLOR_GREEN "%s\n", ET_VERSION);

	if (setjmp(abortframe))
	{
		Sys_Error("Error during initialization");
	}

	// do this before anything else decides to push events
	Com_InitPushEvent();

	Com_InitSmallZoneMemory();
	Cvar_Init();

	// prepare enough of the subsystems to handle
	// cvar and command buffer management
	Com_ParseCommandLine(commandLine);

	Cbuf_Init();

	// override anything from the config files with command line args
	Com_StartupVariable(NULL);

	Com_InitZoneMemory();
	Cmd_Init();

	// get the developer cvar set as early as possible
	Com_StartupVariable("developer");

	// get console color as early as possible
	com_ansiColor = Cvar_Get("com_ansiColor", "1", CVAR_ARCHIVE);

	// init this early
	Com_StartupVariable("com_ignorecrash");
	com_ignorecrash = Cvar_Get("com_ignorecrash", "0", 0);

	// init crashed variable as early as possible
	com_crashed = Cvar_Get("com_crashed", "0", CVAR_TEMP);

	// init process id
	com_pid = Cvar_Get("com_pid", va("%d", Sys_PID()), CVAR_ROM);

	// done early so bind command exists
	CL_InitKeyCommands();

	FS_InitFilesystem();

	Com_InitJournaling();

	Cbuf_AddText(va("exec %s\n", CONFIG_NAME_DEFAULT));

	com_masterServer = Cvar_Get("com_masterServer", MASTER_SERVER_NAME, CVAR_INIT | CVAR_NOTABCOMPLETE);
	com_motdServer   = Cvar_Get("com_motdServer", MOTD_SERVER_NAME, CVAR_INIT | CVAR_NOTABCOMPLETE);
	com_updateServer = Cvar_Get("com_updateServer", UPDATE_SERVER_NAME, CVAR_INIT | CVAR_NOTABCOMPLETE);
	com_downloadURL  = Cvar_Get("com_downloadURL", DOWNLOAD_SERVER_URL, CVAR_INIT | CVAR_NOTABCOMPLETE);

	// master servers
	// moved here from SV_Init, so they can't be overridden by config
	Cvar_Get("sv_master1", "etmaster.idsoftware.com", CVAR_PROTECTED);
	Cvar_Get("sv_master2", com_masterServer->string, CVAR_INIT);

	// skip the etconfig.cfg if "safe" is on the command line
	if (!Com_SafeMode())
	{
		char *cl_profileStr;
		char *defaultProfile = NULL;

		safeMode = qfalse;

		(void) FS_ReadFile(DEFAULT_PROFILE_DAT, (void **)&defaultProfile);

		if (defaultProfile)
		{
			char *text_p = defaultProfile;
			char *token  = COM_Parse(&text_p);

			if (token && token[0])
			{
				Cvar_Set("cl_defaultProfile", token);

				// a profile set on the command line takes precedence over the default one
				if (!Cvar_VariableString("cl_profile")[0])
				{
					Cvar_Set("cl_profile", token);
				}
			}

			FS_FreeFile(defaultProfile);
		}

		cl_profileStr = Cvar_VariableString("cl_profile");

#ifdef DEDICATED
		com_pidfile = Cvar_Get("com_pidfile", "etlegacy_server.pid", CVAR_INIT | CVAR_PROTECTED);
#else
		com_pidfile = Cvar_Get("com_pidfile", va("profiles/%s/profile.pid", Cvar_VariableString("cl_profile")), CVAR_INIT | CVAR_PROTECTED);
#endif

		if (cl_profileStr[0])
		{
			// check existing pid file and make sure it's ok
			if (!Com_CheckProfile())
			{
#if !defined(DEDICATED) && !defined(ETLEGACY_DEBUG)
				test = Sys_Dialog(DT_YES_NO, "ET:L crashed last time it was running. Do you want to reset settings to default values?\n\nNote:\nIf you are running several client instances ensure a different value\nof CVAR fs_homepath is set for each client.\nOtherwise the same profile path is used which may cause other side effects.", "Reset settings") == DR_YES;
#else
				test = qfalse;
#endif
				if (test)
				{
					Com_Printf("WARNING: profile.pid found for profile '%s' - system settings will revert to defaults\n", cl_profileStr);
					// set crashed state
					Cbuf_AddText("set com_crashed 1\n");
				}
			}

			// write a new one
			if (!Sys_WritePIDFile())
			{
				Com_Printf("^3WARNING: couldn't write %s\n", com_pidfile->string);
			}

			// exec the config
			Cbuf_AddText(va("exec profiles/%s/%s\n", cl_profileStr, CONFIG_NAME));
		}
		else
		{
			Cbuf_AddText(va("exec %s\n", CONFIG_NAME));
		}
	}

#ifdef FEATURE_DBMS
	if (!DB_Init())
	{
		Com_Printf("SQLite3 ETL WARNING: DBMS not init as intended!\n");
	}
#endif

#if defined(FEATURE_PAKISOLATION) && !defined(DEDICATED)
	FS_InitWhitelist();
#endif

	Cbuf_AddText("exec autoexec.cfg\n");

	// reset crashed state
	Cbuf_AddText("set com_crashed 0\n");

	// execute the queued commands
	Cbuf_Execute();

	// override anything from the config files with command line args
	Com_StartupVariable(NULL);

#ifdef DEDICATED
	// default to internet dedicated, not LAN dedicated
	com_dedicated = Cvar_Get("dedicated", "2", CVAR_INIT);
#else
	com_dedicated = Cvar_Get("dedicated", "0", CVAR_LATCH);
#endif
	// allocate the stack based hunk allocator
	Com_InitHunkMemory();

#ifdef DEDICATED
	Com_InitTVZoneMemory();
#endif

	// if any archived cvars are modified after this, we will trigger a writing
	// of the config file
	cvar_modifiedFlags &= ~CVAR_ARCHIVE;

	// init commands and vars
	//
	// no need to latch this in ET, our recoil is framerate independant
	com_maxfps = Cvar_Get("com_maxfps", "125", CVAR_ARCHIVE /*|CVAR_LATCH*/);
	Cvar_CheckRange(com_maxfps, 20, 500, qtrue);

	com_maxfpsUnfocused = Cvar_Get("com_maxfpsUnfocused", "-1", CVAR_ARCHIVE);
	Cvar_CheckRange(com_maxfpsUnfocused, -1, 500, qtrue);

	com_maxfpsMinimized = Cvar_Get("com_maxfpsMinimized", "-1", CVAR_ARCHIVE);
	Cvar_CheckRange(com_maxfpsMinimized, -1, 500, qtrue);

	com_developer = Cvar_Get("developer", "0", CVAR_TEMP);
	com_logfile   = Cvar_Get("logfile", "0", CVAR_TEMP);

	com_timescale = Cvar_Get("timescale", "1", CVAR_CHEAT | CVAR_SYSTEMINFO);
	com_fixedtime = Cvar_Get("fixedtime", "0", CVAR_CHEAT);
	com_showtrace = Cvar_Get("com_showtrace", "0", CVAR_CHEAT);
	com_viewlog   = Cvar_Get("viewlog", "0", CVAR_CHEAT);
	com_speeds    = Cvar_Get("com_speeds", "0", 0);
	com_timedemo  = Cvar_Get("timedemo", "0", CVAR_CHEAT);

#ifdef DEDICATED
	com_watchdog     = Cvar_Get("com_watchdog", "60", CVAR_ARCHIVE_ND);
	com_watchdog_cmd = Cvar_Get("com_watchdog_cmd", "", CVAR_ARCHIVE_ND);
#endif

	cl_paused       = Cvar_Get("cl_paused", "0", CVAR_ROM);
	sv_paused       = Cvar_Get("sv_paused", "0", CVAR_ROM);
	com_sv_running  = Cvar_Get("sv_running", "0", CVAR_ROM | CVAR_NOTABCOMPLETE);
	com_cl_running  = Cvar_Get("cl_running", "0", CVAR_ROM | CVAR_NOTABCOMPLETE);
	com_buildScript = Cvar_Get("com_buildScript", "0", 0);

	con_drawnotify  = Cvar_Get("con_drawnotify", "0", CVAR_CHEAT);
	con_numNotifies = Cvar_Get("con_numNotifies", "4", CVAR_CHEAT);

	com_introPlayed = Cvar_Get("com_introplayed", "0", CVAR_ARCHIVE);

	// this cvar is the single entry point of the entire extension system
	Cvar_Get("//trap_GetValue", va("%i", COM_TRAP_GETVALUE), CVAR_PROTECTED | CVAR_ROM | CVAR_NOTABCOMPLETE);

#if idppc
	com_altivec = Cvar_Get("com_altivec", "1", CVAR_ARCHIVE);
#endif

	com_unfocused = Cvar_Get("com_unfocused", "0", 0);
	com_minimized = Cvar_Get("com_minimized", "0", 0);

	com_recommendedSet = Cvar_Get("com_recommendedSet", "0", CVAR_ARCHIVE);

	com_hunkused      = Cvar_Get("com_hunkused", "0", 0);
	com_hunkusedvalue = 0;

	if (com_dedicated->integer)
	{
		if (!com_viewlog->integer)
		{
			Cvar_Set("viewlog", "1");
		}
	}

	if (com_developer->integer)
	{
		Cmd_AddCommand("error", Com_Error_f, "Just throw a fatal error to test error shutdown procedures.");
		Cmd_AddCommand("crash", Com_Crash_f, "A way to force a bus error for development reasons.");
		Cmd_AddCommand("freeze", Com_Freeze_f, "Just freeze in place for a given number of seconds to test error recovery.");
		Win_ShowConsole(com_viewlog->integer, qtrue);
	}
	else
	{
		Win_ShowConsole(com_viewlog->integer, qfalse);
	}

	Cmd_AddCommand("quit", Com_Quit_f, "Quits the game.");
	Cmd_AddCommand("changeVectors", MSG_ReportChangeVectors_f, "Prints out a table from the current statistics for copying to code.");
	Cmd_AddCommand("writeconfig", Com_WriteConfig_f, "Write the config file to a specific name.");
	Cmd_AddCommand("update", Com_Update_f, "Updates the game to latest version.");
	Cmd_AddCommand("download", Com_Download_f, "Downloads a pk3 from the URL set in cvar com_downloadURL.");

#ifdef FEATURE_DBMS
	Cmd_AddCommand("saveDB", DB_SaveMemDB_f, "Saves the internal memory database to disk.");
	if (com_developer->integer)
	{
		Cmd_AddCommand("sql", DB_ExecSQLCommand_f, "Executes an sql command.");
	}
#endif
	Cmd_AddCommand("versionInfo", Com_VersionInfo_f, "Print out the version information of the binary.");

	com_version = Cvar_Get("version", FAKE_VERSION, CVAR_ROM | CVAR_SERVERINFO);

	com_motd       = Cvar_Get("com_motd", "1", 0);
	com_motdString = Cvar_Get("com_motdString", "", CVAR_ROM);

	com_updatemessage = Cvar_Get("com_updatemessage", "New version available. Do you want to update now?", 0);

	Sys_Init();

	// Pick a random port value
	Com_RandomBytes(&qport, sizeof(int));
	Netchan_Init(qport & 0xffff);

	VM_Init();
	SV_Init();

	com_dedicated->modified = qfalse;
	if (!com_dedicated->integer)
	{
		CL_Init();
	}

	Com_UpdateVarsClean(CLEAR_ALL);

	// set com_frameTime so that if a map is started on the
	// command line it will still be able to count on com_frameTime
	// being random enough for a serverid
	com_frameTimeUS = Com_Microseconds();
	com_frameTime   = com_frameTimeUS / 1000;

	// add + commands from command line
	if (!Com_AddStartupCommands())
	{
		// if the user didn't give any commands, run default action
	}

	NET_Init();

	CL_StartHunkUsers();

	// start in full screen ui mode
	Cvar_Set("r_uiFullScreen", "1");

#if idppc
	Com_DetectAltivec();
	Com_Printf("Altivec support is %s\n", com_altivec->integer ? "enabled" : "disabled");
#endif

#ifdef LEGACY_AUTH
	Auth_Init();
#endif

	// force recommendedSet and don't do vid_restart if in safe mode
	if (!com_recommendedSet->integer && !safeMode)
	{
		Com_SetRecommended();
		Cbuf_ExecuteText(EXEC_APPEND, "vid_restart\n");
	}
	Cvar_Set("com_recommendedSet", "1");

	if (!com_dedicated->integer)
	{
		// Don't play intro movie if already played
		if (!com_introPlayed->integer)
		{
			Cbuf_AddText("cinematic etintro.roq\n");
			Cvar_Set("com_introPlayed", "1");
		}
	}

#ifdef FEATURE_TRACKER
	// This can only be initialized after network initialization is complete, hence it's not in SV_Init();
	if (com_dedicated->integer)
	{
		Tracker_Init();
	}
#endif

	com_fullyInitialized = qtrue;
	Com_Printf("----- Common Initialized -------\n");
}

//==================================================================

/**
 * @brief Com_WriteConfigToFile
 * @param[in] filename
 * @param[in] nodefaults
 */
void Com_WriteConfigToFile(const char *filename, qboolean nodefaults)
{
	fileHandle_t f;

	f = FS_FOpenFileWrite(filename);
	if (!f)
	{
		Com_Printf("Couldn't write %s.\n", filename);
		return;
	}

	FS_Printf(f, "// generated by %s do not modify\n", ET_VERSION);
	Key_WriteBindings(f);
	Cvar_WriteVariables(f, nodefaults);
	FS_FCloseFile(f);
}

/**
 * @brief Writes key bindings and archived cvars to config file if modified
 */
void Com_WriteConfiguration(void)
{
	// if we are quiting without fully initializing, make sure
	// we don't write out anything
	if (!com_fullyInitialized)
	{
		return;
	}

	if (com_noConfigWrite)
	{
		return;
	}

	if (!(cvar_modifiedFlags & CVAR_ARCHIVE))
	{
		return;
	}
	cvar_modifiedFlags &= ~CVAR_ARCHIVE;

	{
		char *cl_profileStr = Cvar_VariableString("cl_profile");

		if (cl_profileStr[0])
		{
			Com_WriteConfigToFile(va("profiles/%s/%s", cl_profileStr, CONFIG_NAME), qfalse);
		}
		else
		{
			Com_WriteConfigToFile(CONFIG_NAME, qfalse);
		}
	}
}

/**
 * @brief Write the config file to a specific name
 */
void Com_WriteConfig_f(void)
{
	char     filename[MAX_QPATH];
	int      arg        = 1;
	qboolean nodefaults = qfalse;

	// Explicit console writes remain available when automatic saving is disabled.
	if (com_noConfigWrite && cmd_inExec)
	{
		Com_Printf("Config writing from exec disabled by --no-config-write.\n");
		return;
	}

	if (Cmd_Argc() < 2)
	{
		Com_Printf("Usage: writeconfig [options] <filename>\n"
		           "Use '-nd' or '-no-defaults' to omit writing cvars at default values.\n");
		return;
	}

	if (!Q_stricmp(Cmd_Argv(arg), "-nd") || !Q_stricmp(Cmd_Argv(arg), "-no-defaults"))
	{
		nodefaults = qtrue;
		arg++;
	}

	Q_strncpyz(filename, Cmd_Argv(arg), sizeof(filename));
	COM_DefaultExtension(filename, sizeof(filename), ".cfg");

	if (!COM_CompareExtension(filename, ".cfg"))
	{
		Com_Printf("Com_WriteConfig_f: Only the '.cfg' extension is supported by this command!\n");
		return;
	}

	if (!FS_FilenameCompare(filename, "default.cfg")
	    || !FS_FilenameCompare(filename, "default_left.cfg"))
	{
		Com_Printf("Com_WriteConfig_f: filename '%s' is reserved.\n", filename);
		return;
	}

	Com_Printf("Writing %s%s.\n", filename, nodefaults ? " (no default values)" : "");
	Com_WriteConfigToFile(filename, nodefaults);
}

static void Com_VersionInfo_f(void)
{
#ifdef DEDICATED
	Com_Printf("%s %s dedicated server (%s)\n", Q3_VERSION, CPUSTRING, __DATE__);
#else
	Com_Printf("Client: %s\n", ET_VERSION);
	Com_Printf("Masked as: " FAKE_VERSION "\n");
#endif
	Com_Printf("Built: %s\n", PRODUCT_BUILD_TIME);
	Com_Printf("Build features: %s\n", PRODUCT_BUILD_FEATURES);
}

/**
 * @brief Com_ModifyMsec
 * @param[in] msec
 * @return
 */
int Com_ModifyMsec(int msec)
{
	int clampTime;

	// modify time for debugging values
	if (com_fixedtime->integer)
	{
		msec = com_fixedtime->integer;
	}
	else if (com_timescale->value != 0.f)
	{
		msec *= com_timescale->value;
	}

	// don't let it scale below 1 msec
	if (msec < 1) // && com_timescale->value
	{
		msec = 1;
	}

	if (com_dedicated->integer)
	{
		// dedicated servers don't want to clamp for a much longer
		// period, because it would mess up all the client's views
		// of time.
		if (com_sv_running->integer && msec > 500 && msec < 500000)
		{
			Com_Printf("Hitch warning: %i msec frame time\n", msec);
		}
		clampTime = 5000;
	}
	else if (!com_sv_running->integer)
	{
		// clients of remote servers do not want to clamp time, because
		// it would skew their view of the server's time temporarily
		clampTime = 5000;
	}
	else
	{
		// for local single player gaming
		// we may want to clamp the time to prevent players from
		// flying off edges when something hitches.
		clampTime = 200;
	}

	if (msec > clampTime)
	{
		msec = clampTime;
	}

	return msec;
}

#ifdef DEDICATED
/**
 * @brief Com_WatchDog
 */
static void Com_WatchDog(void)
{
	static int      watchdogTime = 0;
	static qboolean watchWarn    = qfalse;

	if (com_dedicated->integer && !com_sv_running->integer && com_watchdog->integer)
	{
		if (watchdogTime == 0)
		{
			watchdogTime = Sys_Milliseconds();
		}
		else
		{
			if (!watchWarn && Sys_Milliseconds() - watchdogTime > (com_watchdog->integer - 4) * 1000)
			{
				Com_Printf("WARNING: watchdog will trigger in 4 seconds\n");
				watchWarn = qtrue;
			}
			else if (Sys_Milliseconds() - watchdogTime > com_watchdog->integer * 1000)
			{
				Com_Printf("Idle Server with no map - triggering watchdog\n");
				watchdogTime = 0;
				watchWarn    = qfalse;
				if (com_watchdog_cmd->string[0] == '\0')
				{
					Cbuf_AddText("quit\n");
				}
				else
				{
					Cbuf_AddText(va("%s\n", com_watchdog_cmd->string));
				}
			}
		}
	}
}
#endif

/**
 * @brief Com_TimeVal
 * @param[in] minUsec
 * @return
 */
int64_t Com_TimeVal(int64_t minUsec)
{
	int64_t timeVal;

	timeVal = Sys_Microseconds() - com_frameTimeUS;

	if (timeVal >= minUsec)
	{
		timeVal = 0;
	}
	else
	{
		timeVal = minUsec - timeVal;
	}

	return timeVal;
}

/**
 * @brief Com_Frame
 */
void Com_Frame(void)
{
	int            msec;
	int64_t        timeVal, timeValSV, minUsec = 0;
	static int64_t lastTime = 0, lastTimeUS = 0, bias = 0;
	int            timeBeforeFirstEvents;
	int            timeBeforeServer;
	int            timeBeforeEvents;
	int            timeBeforeClient;
	int            timeAfter;

	if (setjmp(abortframe))
	{
		return;         // an ERR_DROP was thrown
	}

	// init to zero.
	// also: might be clobbered by `longjmp' or `vfork'
	timeBeforeFirstEvents = 0;
	timeBeforeServer      = 0;
	timeBeforeEvents      = 0;
	timeBeforeClient      = 0;
	timeAfter             = 0;

	// write config file if anything changed
	Com_WriteConfiguration();

	// if "viewlog" has been modified, show or hide the log console
	if (com_viewlog->modified)
	{
		if (!com_dedicated->integer)
		{
			Win_ShowConsole(com_viewlog->integer, qfalse);
		}

		com_viewlog->modified = qfalse;
	}

	// main event loop
	if (com_speeds->integer)
	{
		timeBeforeFirstEvents = Sys_Milliseconds();
	}

	// we may want to spin here if things are going too fast
	// Figure out how much time we have
	if (!com_timedemo->integer)
	{
		if (com_dedicated->integer)
		{
			minUsec = SV_FrameMsec() * 1000;
		}
		else
		{
			if (
				com_minimized->integer
				&& !Cvar_VariableString("cl_downloadName")[0]          // don't set different minMsec while downloading
				&& Cvar_VariableIntegerValue("cl_demorecording") == 0  // don't set different minMsec while recording
				)
			{
				if (com_maxfpsMinimized->integer < 0)  // default
				{
					minUsec = 100000; // = 1000/10;
				}
				else if (com_maxfpsMinimized->integer > 0)
				{
					minUsec = 1000000 / com_maxfpsMinimized->integer;
				}
			}
			else if (
				com_unfocused->integer
				&& !Cvar_VariableString("cl_downloadName")[0]          // don't set different minMsec while downloading
				&& Cvar_VariableIntegerValue("cl_demorecording") == 0  // don't set different minMsec while recording
				)
			{
				if (com_maxfpsUnfocused->integer < 0)  // default
				{
					minUsec = 1000000 / (com_maxfps->integer / 2);
				}
				else if (com_maxfpsUnfocused->integer > 0)
				{
					minUsec = 1000000 / com_maxfpsUnfocused->integer;
				}
			}
			else if (com_maxfps->integer < 0)
			{
				minUsec = 1000;
			}

			// fallback to com_maxfps
			if (minUsec == 0)
			{
				minUsec = 1000000 / com_maxfps->integer;
			}

			timeVal = com_frameTimeUS - lastTimeUS;
			bias   += timeVal - minUsec;

			if (bias > minUsec)
			{
				bias = minUsec;
			}

			// Adjust minUsec if previous frame took too long to render so
			// that framerate is stable at the requested value.
			minUsec -= bias;
		}
	}
	else
	{
		minUsec = 1000;
	}

	// when a low-latency backend limits the frame rate to com_maxfps on the
	// driver side (r_vkAntiLag 2), the engine must not double-throttle the
	// frame loop - the driver's pacing takes over
	if (CL_AntiLagActive())
	{
		minUsec = 1000;
	}

	do
	{
		if (com_sv_running->integer)
		{
			timeValSV = (int64_t)SV_SendQueuedPackets() * 1000;
			timeVal   = Com_TimeVal(minUsec);

			if (timeValSV < timeVal)
			{
				timeVal = timeValSV;
			}
		}
		else
		{
			timeVal = Com_TimeVal(minUsec);
		}

		if (timeVal < 1000)
		{
			NET_Sleep(0);
		}
		else
		{
			NET_Sleep(timeVal - 1000);
		}
	}
	while (Com_TimeVal(minUsec));

#ifndef DEDICATED
	IN_Frame();
#endif

	lastTimeUS      = com_frameTimeUS;
	lastTime        = com_frameTime;
	com_frameTimeUS = Com_EventLoop();
	com_frameTime   = com_frameTimeUS / 1000;

	msec = com_frameTime - lastTime;

	Cbuf_Execute();

#if idppc
	if (com_altivec->modified)
	{
		Com_DetectAltivec();
		com_altivec->modified = qfalse;
	}
#endif

	// mess with msec if needed
	msec = Com_ModifyMsec(msec);

	// server side
	if (com_speeds->integer)
	{
		timeBeforeServer = Sys_Milliseconds();
	}

	SV_Frame(msec);

	// if "dedicated" has been modified, start up
	// or shut down the client system.
	// Do this after the server may have started,
	// but before the client tries to auto-connect
	if (com_dedicated->modified)
	{
		// get the latched value
		Cvar_Get("dedicated", "0", 0);
		com_dedicated->modified = qfalse;
		if (!com_dedicated->integer)
		{
			CL_Init();
			Win_ShowConsole(com_viewlog->integer, qfalse);
		}
		else
		{
			CL_Shutdown();
			Win_ShowConsole(1, qtrue);
		}
	}

	// client system
	if (!com_dedicated->integer)
	{
		// run event loop a second time to get server to client packets
		// without a frame of latency
		if (com_speeds->integer)
		{
			timeBeforeEvents = Sys_Milliseconds();
		}

		Com_EventLoop();
		Cbuf_Execute();

		// client side
		if (com_speeds->integer)
		{
			timeBeforeClient = Sys_Milliseconds();
		}

		CL_Frame(msec);

		if (com_speeds->integer)
		{
			timeAfter = Sys_Milliseconds();
		}
	}
	else if (com_speeds->integer)
	{
		timeAfter        = Sys_Milliseconds();
		timeBeforeEvents = timeAfter;
		timeBeforeClient = timeAfter;
	}

#ifdef DEDICATED
	// watchdog
	Com_WatchDog();
#endif

	// report timing information
	if (com_speeds->integer)
	{
		int all, sv, sev, cev, cl;

		all = timeAfter - timeBeforeServer;
		sv  = timeBeforeEvents - timeBeforeServer;
		sev = timeBeforeServer - timeBeforeFirstEvents;
		cev = timeBeforeClient - timeBeforeEvents;
		cl  = timeAfter - timeBeforeClient;
		sv -= time_game;
		cl -= time_frontend + time_backend;

		Com_Printf("frame:%i all:%3i sv:%3i sev:%3i cev:%3i cl:%3i gm:%3i rf:%3i bk:%3i\n",
		           com_frameNumber, all, sv, sev, cev, cl, time_game, time_frontend, time_backend);
	}

	// trace optimization tracking
	if (com_showtrace->integer)
	{
		extern int c_traces, c_brush_traces, c_patch_traces;
		extern int c_pointcontents;

		Com_Printf("%4i traces  (%ib %ip) %4i points\n", c_traces,
		           c_brush_traces, c_patch_traces, c_pointcontents);
		c_traces        = 0;
		c_brush_traces  = 0;
		c_patch_traces  = 0;
		c_pointcontents = 0;
	}

	com_frameNumber++;
}

void Com_CheckDefaultProfileDatExists(void)
{
	// Write out the default profile information when the shutdown is occurring
	char *defaultProfile = Cvar_VariableString("cl_defaultProfile");
	if (defaultProfile && defaultProfile[0] && !FS_FileExists(DEFAULT_PROFILE_DAT))
	{
		fileHandle_t f;
		char         tmpProfile[MAX_CVAR_VALUE_STRING] = { '\0' };
		Q_strncpyz(tmpProfile, defaultProfile, sizeof(tmpProfile));
		Q_CleanStr(tmpProfile);
		Q_CleanDirName(tmpProfile);
		if (FS_FOpenFileByMode(DEFAULT_PROFILE_DAT, &f, FS_WRITE) >= 0)
		{
			FS_Write(va("\"%s\"", tmpProfile), strlen(tmpProfile) + 2, f);
			FS_FCloseFile(f);
		}
	}
}

/**
 * @brief Com_Shutdown
 * @param[in] badProfile
 */
void Com_Shutdown(qboolean badProfile)
{
	Cmd_RemoveCommand("meminfo");
#ifdef ZONE_DEBUG
	Cmd_RemoveCommand("zonelog");
#endif
#ifdef HUNK_DEBUG
	Cmd_RemoveCommand("hunklog");
	Cmd_RemoveCommand("hunksmalllog");
#endif

	// FIXME: common defines more cmds - remove all see Cmd_AddCommand()

	// delete pid file
	if (!badProfile && FS_FileExists(Cvar_VariableString("com_pidfile")))
	{
		if (FS_Delete(Cvar_VariableString("com_pidfile")) == 0)
		{
			Com_Printf("Com_Shutdown warning - can't delete PID file %s%c%s%c%s\n", Cvar_VariableString("fs_homepath"),
			           PATH_SEP, Cvar_VariableString("fs_game"),
			           PATH_SEP, Cvar_VariableString("com_pidfile"));
		}
		else
		{
			Com_Printf("PID file removed.\n");
		}
	}

#ifdef FEATURE_DBMS
	(void) DB_DeInit();
#endif

#ifdef LEGACY_AUTH
	Auth_Shutdown();
#endif

#ifndef DEDICATED
	Com_CheckDefaultProfileDatExists();
#endif

	if (logfile)
	{
		FS_FCloseFile(logfile);
		logfile = 0;
	}

	if (com_journalFile)
	{
		FS_FCloseFile(com_journalFile);
		com_journalFile = 0;
	}
}

/**
===========================================
command line completion
===========================================
*/

/**
 * @brief Field_Clear
 * @param[out] field
 */
void Field_Clear(field_t *field)
{
	Com_Memset(field->buffer, 0, MAX_EDIT_LINE);
	field->cursor = 0;
	field->scroll = 0;
}

void Field_InsertChar(field_t *edit, int ch, qboolean overstrike)
{
	size_t len, stringLen;

	// ctrl-v is paste
	if (ch == CTRL('v'))
	{
		return;
	}

	// ctrl-c clears the field
	if (ch == CTRL('c'))
	{
		return;
	}

	// ctrl-h is backspace
	if (ch == CTRL('h'))
	{
		return;
	}

	// ctrl-a is home
	if (ch == CTRL('a'))
	{
		return;
	}

	// ctrl-e is end
	if (ch == CTRL('e'))
	{
		return;
	}

	len       = strlen(edit->buffer);
	stringLen = Q_UTF8_Strlen(edit->buffer);

	// ignore any other non printable chars
	if (ch < 32)
	{
		return;
	}

	// - 2 to leave room for the leading slash and trailing \0
	if (len == MAX_EDIT_LINE - 2)
	{
		return; // all full
	}

	Q_UTF8_Insert(edit->buffer, (int)stringLen, edit->cursor, ch, overstrike);
	edit->cursor++;

	if (edit->cursor >= edit->widthInChars)
	{
		edit->scroll++;
	}

	if (edit->cursor == stringLen + 1)
	{
		edit->buffer[Q_UTF8_ByteOffset(edit->buffer, edit->cursor)] = 0;
	}
}

static char completionString[MAX_TOKEN_CHARS];
static char shortestMatch[MAX_TOKEN_CHARS];
static int  matchCount;
static int  matchIndex;
static int  cvarMatchMaxWidth;
#define CVAR_COMPLETION_DESCRIPTION_LIMIT  150
#define MAX_COMPLETION_PRINT_MATCHES  2048  // MAX_CVARS
typedef struct
{
	char text[MAX_TOKEN_CHARS];
	qboolean isCvar;
} completionPrintEntry_t;
static completionPrintEntry_t completionPrintEntries[MAX_COMPLETION_PRINT_MATCHES];
static int                    completionPrintEntryCount;
static qboolean               completionCollectCvarSource;
/// field we are working on, passed to Field_AutoComplete(&g_consoleCommand for instance)
static field_t *completionField;

/**
 * @brief FindMatches
 * @param s
 */
static void FindMatches(const char *s)
{
	int i;

	if (Q_stricmpn(s, completionString, strlen(completionString)))
	{
		return;
	}
	matchCount++;
	if (matchCount == 1)
	{
		Q_strncpyz(shortestMatch, s, sizeof(shortestMatch));
		return;
	}

	// cut shortestMatch to the amount common with s
	for (i = 0 ; s[i] ; i++)
	{
		if (tolower(shortestMatch[i]) != tolower(s[i]))
		{
			shortestMatch[i] = 0;
		}
	}
	shortestMatch[i] = 0;
}

static int findMatchIndex;

/**
 * @brief FindIndexMatch
 * @param[in] s
 */
static void FindIndexMatch(const char *s)
{
	//Com_Printf("S: %s CompletionString: %s\n",s,completionString);

	if (Q_stricmpn(s, completionString, strlen(completionString)))
	{
		return;
	}

	//Com_Printf("FindMatchIndex: %i Matchindex: %i Shortestmatch: %s Current Check: %s\n",findMatchIndex,matchIndex,shortestMatch,s);

	if (findMatchIndex == matchIndex)
	{
		Q_strncpyz(shortestMatch, s, sizeof(shortestMatch));
	}

	findMatchIndex++;
}

/**
 * @brief PrintCvarMatchLine
 * @param[in] s
 */
static void PrintCvarMatchLine(const char *s)
{
	char        value[TRUNCATE_LENGTH];
	char        formattedDescription[CVAR_COMPLETION_DESCRIPTION_LIMIT + 4];
	char        *currentValue;
	const char  *description;
	const char  *nameColor;
	const char  *valueColor;
	cvarFlags_t cvarFlags;
	size_t      descriptionOut;
	qboolean    descriptionTruncated;

	currentValue = Cvar_VariableString(s);
	description  = Cvar_VariableDescription(s);
	cvarFlags    = Cvar_Flags(s);

	// User-created cvars commonly come from stale/unknown config "set" entries, highlight them in red.
	nameColor = (cvarFlags & CVAR_USER_CREATED) ? "^j" : "^9";

	// Show value color differently depending if it's default value or not
	valueColor = !Q_stricmp(currentValue, Cvar_DefaultString(s)) ? "^2" : "^3";

	// Strip newline characters and trim long cvar descriptions in completion output.
	descriptionOut       = 0;
	descriptionTruncated = qfalse;
	while (description && *description)
	{
		char currentCharacter = *description++;

		if (currentCharacter == '\n' || currentCharacter == '\r')
		{
			continue;
		}

		if (descriptionOut < CVAR_COMPLETION_DESCRIPTION_LIMIT)
		{
			formattedDescription[descriptionOut++] = currentCharacter;
		}
		else
		{
			descriptionTruncated = qtrue;
			break;
		}
	}

	if (!descriptionTruncated && descriptionOut == CVAR_COMPLETION_DESCRIPTION_LIMIT)
	{
		while (description && *description)
		{
			char currentCharacter = *description++;

			if (currentCharacter != '\n' && currentCharacter != '\r')
			{
				descriptionTruncated = qtrue;
				break;
			}
		}
	}

	if (descriptionTruncated)
	{
		formattedDescription[descriptionOut++] = '.';
		formattedDescription[descriptionOut++] = '.';
		formattedDescription[descriptionOut++] = '.';
	}
	formattedDescription[descriptionOut] = '\0';

	Com_TruncateLongString(value, currentValue);

	// Print cvar descriptions in completion output when available.
	if (formattedDescription[0] != '\0')
	{
		Com_Printf("    %s%-*s^9 = \"%s%s^9\" - ^z%s\n", nameColor, cvarMatchMaxWidth, s, valueColor, value, formattedDescription);
	}
	else
	{
		Com_Printf("    %s%-*s^9 = \"%s%s^9\"\n", nameColor, cvarMatchMaxWidth, s, valueColor, value);
	}
}

/**
 * @brief PrintMatches
 * @param[in] s
 */
static void PrintMatches(const char *s)
{
	if (!Q_stricmpn(s, shortestMatch, strlen(shortestMatch)))
	{
		Com_Printf("    ^5%s\n", s);
	}
}

/**
 * @brief CompletionPrintSortComparator
 * @param[in] a
 * @param[in] b
 * @return
 */
static int CompletionPrintSortComparator(const void *a, const void *b)
{
	const completionPrintEntry_t *entryA = (const completionPrintEntry_t *)a;
	const completionPrintEntry_t *entryB = (const completionPrintEntry_t *)b;
	int                          result;

	result = Q_stricmp(entryA->text, entryB->text);
	if (result != 0)
	{
		return result;
	}

	// Keep commands before cvar details when names collide.
	return (int)entryA->isCvar - (int)entryB->isCvar;
}

/**
 * @brief CompletionPrintReset
 */
static void CompletionPrintReset(void)
{
	completionPrintEntryCount   = 0;
	cvarMatchMaxWidth           = 0;
	completionCollectCvarSource = qfalse;
}

/**
 * @brief CompletionPrintCollect
 * @param[in] s
 */
static void CompletionPrintCollect(const char *s)
{
	if (Q_stricmpn(s, shortestMatch, strlen(shortestMatch)))
	{
		return;
	}

	if (completionPrintEntryCount >= MAX_COMPLETION_PRINT_MATCHES)
	{
		return;
	}

	Q_strncpyz(completionPrintEntries[completionPrintEntryCount].text, s, sizeof(completionPrintEntries[completionPrintEntryCount].text));
	completionPrintEntries[completionPrintEntryCount].isCvar = completionCollectCvarSource;

	// Cache the widest cvar name so all '=' separators can be column aligned for cvar detail lines.
	if (completionCollectCvarSource)
	{
		int matchLength = (int)strlen(s);
		if (matchLength > cvarMatchMaxWidth)
		{
			cvarMatchMaxWidth = matchLength;
		}
	}

	completionPrintEntryCount++;
}

/**
 * @brief CompletionPrintSorted
 * @param[in] printCvarDetails
 */
static void CompletionPrintSorted(qboolean printCvarDetails)
{
	int i;

	qsort(completionPrintEntries, completionPrintEntryCount, sizeof(completionPrintEntries[0]), CompletionPrintSortComparator);

	for (i = 0; i < completionPrintEntryCount; i++)
	{
		if (printCvarDetails && completionPrintEntries[i].isCvar)
		{
			PrintCvarMatchLine(completionPrintEntries[i].text);
		}
		else
		{
			Com_Printf("    ^m%s\n", completionPrintEntries[i].text);
		}
	}
}

/**
 * @brief Field_FindFirstSeparator
 * @param[in] s
 * @return
 */
static char *Field_FindFirstSeparator(char *s)
{
	unsigned int i;

	for (i = 0; i < strlen(s); i++)
	{
		if (s[i] == ';')
		{
			return &s[i];
		}
	}

	return NULL;
}

/**
 * @brief Field_Complete
 * @return
 */
static qboolean Field_Complete(void)
{
	unsigned int completionOffset;

	if (matchCount == 0)
	{
		return qtrue;
	}

	completionOffset = strlen(completionField->buffer) - strlen(completionString);

	Q_strncpyz(&completionField->buffer[completionOffset], shortestMatch,
	           sizeof(completionField->buffer) - completionOffset);

	completionField->cursor = strlen(completionField->buffer);

	if (matchCount == 1)
	{
		Q_strcat(completionField->buffer, sizeof(completionField->buffer), " ");
		completionField->cursor++;
		return qtrue;
	}

	Com_Printf("]%s\n", completionField->buffer);

	return qfalse;
}

#ifndef DEDICATED

/**
 * @brief Field_CompleteKeyname
 */
void Field_CompleteKeyname(void)
{
	matchCount       = 0;
	shortestMatch[0] = 0;

	Key_KeynameCompletion(FindMatches);

	if (!Field_Complete())
	{
		CompletionPrintReset();
		Key_KeynameCompletion(CompletionPrintCollect);
		CompletionPrintSorted(qfalse);
	}
}
#endif // DEDICATED

/**
 * @brief Field_CompleteFilenameMultiple
 * @param[in] dir
 * @param[in] numext
 * @param[in] ext
 * @param[in] allowNonPureFilesOnDisk
 */
void Field_CompleteFilenameMultiple(const char *dir, int numext, const char **ext, qboolean allowNonPureFilesOnDisk)
{
	matchCount       = 0;
	shortestMatch[0] = 0;

	FS_FilenameCompletion(dir, numext, ext, qfalse, FindMatches, allowNonPureFilesOnDisk);

	if (!Field_Complete())
	{
		CompletionPrintReset();
		FS_FilenameCompletion(dir, numext, ext, qfalse, CompletionPrintCollect, allowNonPureFilesOnDisk);
		CompletionPrintSorted(qfalse);
	}
}

/**
 * @brief Field_CompleteFilename
 * @param[in] dir
 * @param[in] ext
 * @param[in] stripExt
 * @param[in] allowNonPureFilesOnDisk
 */
void Field_CompleteFilename(const char *dir, const char *ext, qboolean stripExt, qboolean allowNonPureFilesOnDisk)
{
	const char *tmp[] = { ext };
	matchCount       = 0;
	shortestMatch[0] = 0;

	FS_FilenameCompletion(dir, 1, tmp, stripExt, FindMatches, allowNonPureFilesOnDisk);

	if (!Field_Complete())
	{
		CompletionPrintReset();
		FS_FilenameCompletion(dir, 1, tmp, stripExt, CompletionPrintCollect, allowNonPureFilesOnDisk);
		CompletionPrintSorted(qfalse);
	}
}

/**
 * @brief Field_CompleteCommand
 * @param[in,out] cmd
 * @param[in] doCommands
 * @param[in] doCvars
 */
void Field_CompleteCommand(char *cmd, qboolean doCommands, qboolean doCvars)
{
	int      completionArgument = 0;
	int      cmdArgc            = 0;
	qboolean hasTrailingSpace   = qfalse;

	// Skip leading whitespace and quotes
	cmd = Com_SkipCharset(cmd, " \"");

	Cmd_TokenizeStringIgnoreQuotes(cmd);
	cmdArgc            = Cmd_Argc();
	completionArgument = cmdArgc;

	// If there is trailing whitespace on the cmd
	if (*(cmd + strlen(cmd) - 1) == ' ')
	{
		hasTrailingSpace    = qtrue;
		completionString[0] = 0;
		completionArgument++;
	}
	else
	{
		char *c;

		c = Cmd_Argv(completionArgument - 1);

		if (!c)
		{
			return;
		}

		Q_strncpyz(completionString, c, sizeof(completionString));
		//completionString = Cmd_Argv(completionArgument - 1);
	}

#if defined(SLASH_COMMAND) && !defined(DEDICATED)
	// Unconditionally add a '\' to the start of the buffer
	if (completionField->buffer[0] &&
	    completionField->buffer[0] != '\\')
	{
		if (completionField->buffer[0] != '/')
		{
			// Buffer is full, refuse to complete
			if (strlen(completionField->buffer) + 1 >=
			    sizeof(completionField->buffer))
			{
				return;
			}

			memmove(&completionField->buffer[1],
			        &completionField->buffer[0],
			        strlen(completionField->buffer) + 1);
			completionField->cursor++;
		}

		completionField->buffer[0] = '\\';
	}
#endif // SLASH_COMMAND

	if (completionArgument > 1)
	{
		const char  *baseCmd = Cmd_Argv(0);
		char        *p;
		cvarFlags_t baseCmdFlags = CVAR_NONEXISTENT;

#if defined(SLASH_COMMAND) && !defined(DEDICATED)
		// This should always be true
		if (baseCmd[0] == '\\' || baseCmd[0] == '/')
		{
			baseCmd++;
		}
#endif // SLASH_COMMAND

		if ((p = Field_FindFirstSeparator(cmd)))
		{
			Field_CompleteCommand(p + 1, qtrue, qtrue);   // Compound command
		}
		else
		{
			if (hasTrailingSpace && cmdArgc == 1 && doCvars)
			{
				baseCmdFlags = Cvar_Flags(baseCmd);

				// If TAB is pressed on a complete single cvar token, always print its formatted info line.
				if (!(baseCmdFlags & CVAR_NONEXISTENT))
				{
					cvarMatchMaxWidth = (int)strlen(baseCmd);
					PrintCvarMatchLine(baseCmd);
					return;
				}
			}

			Cmd_CompleteArgument(baseCmd, cmd, completionArgument);
		}
	}
	else
	{
#if SLASH_COMMAND
		if (completionString[0] == '\\' || completionString[0] == '/')
		{
			memmove(completionString, completionString + 1, sizeof(completionString) - 1);
			//completionString++;
		}
#endif

		matchCount       = 0;
		shortestMatch[0] = 0;

		if (strlen(completionString) == 0)
		{
			return;
		}

		if (doCommands)
		{
			Cmd_CommandCompletion(FindMatches);
		}

		if (doCvars)
		{
			Cvar_CommandCompletion(FindMatches);
		}

		if (!Field_Complete())
		{
			// Run through again, collect matches, then print in alphabetical order.
			CompletionPrintReset();

			if (doCommands)
			{
				completionCollectCvarSource = qfalse;
				Cmd_CommandCompletion(CompletionPrintCollect);
			}

			if (doCvars)
			{
				completionCollectCvarSource = qtrue;
				Cvar_CommandCompletion(CompletionPrintCollect);
			}

			CompletionPrintSorted(qtrue);
		}
	}
}

static qboolean modCompleteDone = qfalse;

qboolean Field_CompleteMod()
{
	modCompleteDone = qfalse;

	if (!CL_GameCompleteCommand())
	{
		return qfalse;
	}
	modCompleteDone = qtrue;

	if (!Field_Complete())
	{
		CL_GameCompleteCommand();
	}

	return qtrue;
}

void Field_CompleteModSuggestion(char *value)
{
	if (modCompleteDone)
	{
		PrintMatches(value);
	}
	else
	{
		FindMatches(value);
	}
}

/**
 * @brief Com_GetHunkInfo
 * @param[out] hunkused
 * @param[out] hunkexpected
 */
void Com_GetHunkInfo(int *hunkused, int *hunkexpected)
{
	*hunkused     = com_hunkusedvalue;
	*hunkexpected = com_expectedhunkusage;
}

/**
 * @brief Field_LastWhiteSpace
 * @param[out] field
 * @return
 */
static int Field_LastWhiteSpace(field_t *field)
{
	int      i = 0, lastSpace = 0;
	qboolean insideQuotes = qfalse;

	for (; i < strlen(field->buffer); i++)
	{
		if (field->buffer[i] == ' ' && !insideQuotes)
		{
			lastSpace = i;
		}
		if (field->buffer[i] == '\"')
		{
			insideQuotes = !insideQuotes;
		}
		else if (field->buffer[i] == 0)
		{
			break;
		}
	}

	if (insideQuotes)
	{
		return -1;
	}

	return lastSpace;
}

/**
 * @brief Console_RemoveHighlighted
 * @param[in,out] field
 * @param[in] completionOffset
 */
void Console_RemoveHighlighted(field_t *field, int *completionOffset)
{
	if (!*completionOffset)
	{
		return;
	}

	if (strlen(field->buffer) > *completionOffset + 1)
	{
		field->buffer[*completionOffset + 1] = '\0';
		field->cursor                        = *completionOffset + 1;
	}

	*completionOffset = 0;
}

/**
 * @brief Console_AutoComplete
 * @param[in,out] field
 * @param[in,out] completionOffset
 */
void Console_AutoComplete(field_t *field, int *completionOffset)
{
	int lastSpace = 0;

	Cmd_TokenizeStringIgnoreQuotes(field->buffer);

	if (!*completionOffset)
	{
		int completionArgument = 0;

		matchCount       = 0;
		matchIndex       = 0;
		shortestMatch[0] = 0;

		// Multiple matches
		// Use this to skip this function if there are more than one command (or the command is ready and waiting a new list
		completionArgument = Cmd_Argc();

		// If there is trailing whitespace on the cmd
		if (*(field->buffer + strlen(field->buffer) - 1) == ' ')
		{
			completionArgument++;
		}

		Field_AutoComplete(field);

		if (matchCount <= 1)
		{
			return;
		}

		// We will skip this hightlight method if theres more than one command given
		if (completionArgument > 1)
		{
			return;
		}

		lastSpace = Field_LastWhiteSpace(field);
		if (lastSpace < 0)
		{
			return;
		}

		Com_sprintf(field->buffer + lastSpace + 1, sizeof(field->buffer) - lastSpace - 1, "%s", shortestMatch);
		*completionOffset = field->cursor = strlen(field->buffer);
	}
	else if (*completionOffset && matchCount > 1)
	{
		// get the next match and show instead
		matchIndex++;
		if (matchIndex == matchCount)
		{
			matchIndex = 0;
		}
		findMatchIndex = 0;

#if SLASH_COMMAND
		if (completionString[0] == '\\' || completionString[0] == '/')
		{
			memmove(completionString, completionString + 1, sizeof(completionString) - 1);
		}
#endif // SLASH_COMMAND

		Cmd_CommandCompletion(FindIndexMatch);
		Cvar_CommandCompletion(FindIndexMatch);

		lastSpace = Field_LastWhiteSpace(field);
		if (lastSpace < 0)
		{
			*completionOffset = 0;
			return;
		}

		Com_sprintf(field->buffer + lastSpace + 1, sizeof(field->buffer) - lastSpace - 1, "%s", shortestMatch);
		field->cursor = strlen(field->buffer);
	}
	else
	{
		*completionOffset = 0;
		Field_AutoComplete(field);
	}
}

/**
 * @brief Perform Tab expansion
 *
 * @param[in] field
 */
void Field_AutoComplete(field_t *field)
{
	completionField = field;
	Field_CompleteCommand(completionField->buffer, qtrue, qtrue);
}

/**
 * @brief fills string array with len random bytes, preferably from the OS randomizer
 * @author ioquake3
 *
 * @param[in,out] string
 * @param[in] len
 */
void Com_RandomBytes(void *bytes, int len)
{
	int  i;
	byte *tmp = bytes;

	if (Sys_RandomBytes(bytes, len))
	{
		return;
	}

	Com_Printf("Com_RandomBytes: using weak randomization\n");

	srand(time(NULL));
	for (i = 0; i < len; i++)
	{
		tmp[i] = (byte)(rand() % 255);
	}
}

/**
 * @brief Com_ParseUA
 * @param[in,out] ua
 * @param[in] string
 */
void Com_ParseUA(userAgent_t *ua, const char *string)
{
	if (!string)
	{
		return;
	}
	// store any full et version string
	Q_strncpyz(ua->string, string, sizeof(ua->string));
	// check for compatibility (only accept of own kind)
	if (!Q_strncmp(string, PRODUCT_LABEL, strlen(PRODUCT_LABEL)))
	{
		int          major = 0, minor = 0, patch = 0, commit = 0;
		unsigned int versionInt = 0;

		ua->compatible = BITS(1); // basic level compatibility
		// match version string, or leave it as zero
		Q_sscanf(string, PRODUCT_LABEL " v%17[0-9.]-*", ua->version);

		if (*ua->version)
		{
			Q_sscanf(string, PRODUCT_LABEL " v%2i.%3i.%2i-%4i-*", &major, &minor, &patch, &commit);
		}
		versionInt = ETL_VERSION(major, minor, patch, commit);

		// authentication was added around here
		if (ETL_VERSION(2, 81, 1, 0) <= versionInt)
		{
			ua->compatible = BITS(2);
		}
	}
}
