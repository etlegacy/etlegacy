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
 * @file cl_demo.c
 */

#include "client.h"

#ifdef ETLEGACY_DEBUG
#define DEMODEBUG(msg, ...) if (Cvar_VariableIntegerValue("demo_debug")) { Com_Printf("^1%s()^2: DEBUG " msg, __FUNCTION__, ## __VA_ARGS__); }
#define Com_FuncDPrinf(msg, ...) Com_DPrintf("%s(): " msg, __FUNCTION__, ## __VA_ARGS__)
#define Com_FuncPrinf(msg, ...) Com_Printf("%s(): " msg, __FUNCTION__, ## __VA_ARGS__)
#define Com_FuncError(msg, ...) Com_Error(ERR_FATAL, "%s(): " msg, __FUNCTION__, ## __VA_ARGS__)
#define Com_FuncDrop(msg, ...) Com_Error(ERR_DROP, "%s(): " msg, __FUNCTION__, ## __VA_ARGS__)
#else
#define DEMODEBUG(msg, ...)
#define Com_FuncDPrinf(msg, ...)
#define Com_FuncPrinf Com_Printf
#define Com_FuncError(...) Com_Error(ERR_FATAL, __VA_ARGS__)
#define Com_FuncDrop(...) Com_Error(ERR_DROP, __VA_ARGS__)
#endif

#define MEGABYTES(x) x / 1024.0 / 1024.0
#define MAX_REWIND_BACKUPS 20

#define NEW_DEMOFUNC 1

#if NEW_DEMOFUNC
static int demoPauseTime = 0;
#endif

#if NEW_DEMOFUNC
typedef struct
{
	int numSnaps;
	int lastServerTime;
	int firstServerTime;
	int gameStartTime;
	int gameEndTime;
	//int serverFrameTime;

	//double wantedTime;
	int snapCount;

	int demoPos;
	int snapsInDemo;

	qboolean gotFirstSnap;
	qboolean skipSnap;

	//qboolean hasWarmup;
	qboolean seeking;

	double Overf;

	int firstNonDeltaMessageNumWritten;
} demoInfo_t;

typedef struct
{
	qboolean valid;
	int seekPoint;
	clientActive_t cl;
	clientConnection_t clc;
	clientStatic_t cls;
	int numSnaps;
} rewindBackups_t;

cvar_t *cl_maxRewindBackups;

demoInfo_t      di;
rewindBackups_t *rewindBackups   = NULL;
int             maxRewindBackups = 0;
#endif

demoPlayInfo_t dpi = { 0, 0 };

/**
 * @brief CL_WalkDemoExt
 * @param[in] arg
 * @param[in,out] name
 * @param[in,out] demofile
 * @return
 */
static int CL_WalkDemoExt(const char *arg, char *name, fileHandle_t *demofile)
{
	int i = 0;
	*demofile = 0;

	Com_sprintf(name, MAX_OSPATH, "demos/%s.%s%d", arg, DEMOEXT, PROTOCOL_VERSION);
	FS_FOpenFileRead(name, demofile, qtrue);

	if (*demofile)
	{
		Com_FuncPrinf("Demo file: %s\n", name);
		return PROTOCOL_VERSION;
	}

	Com_FuncPrinf("Not found: %s\n", name);

	while (demo_protocols[i])
	{
		if (demo_protocols[i] == PROTOCOL_VERSION)
		{
			continue;
		}

		Com_sprintf(name, MAX_OSPATH, "demos/%s.%s%d", arg, DEMOEXT, demo_protocols[i]);
		FS_FOpenFileRead(name, demofile, qtrue);
		if (*demofile)
		{
			Com_FuncPrinf("Demo file: %s\n", name);
			return demo_protocols[i];
		}
		else
		{
			Com_FuncPrinf("Not found: %s\n", name);
		}
		i++;
	}

	return -1;
}

// REWIND AND FASTFORWARD

#if NEW_DEMOFUNC
/**
 * @brief CL_PeekSnapshot
 * @param[in] snapshotNumber
 * @param[out] snapshot
 * @return
 */
qboolean CL_PeekSnapshot(int snapshotNumber, snapshot_t *snapshot)
{
	clSnapshot_t *clSnap;
	clSnapshot_t csn;
	int          i, count;
	int          origPosition;
	int          cmd;
	//char         *s;
	char     buffer[16];
	qboolean success = qfalse;
	int      r;
	msg_t    buf;
	byte     bufData[MAX_MSGLEN];
	int      j;
	int      lastPacketTimeOrig;
	int      parseEntitiesNumOrig;
	int      currentSnapNum;
	//int      serverMessageSequence;

	clSnap = &csn;

	if (!clc.demo.playing)
	{
		return qfalse;
	}

	if (snapshotNumber <= cl.snap.messageNum)
	{
		success = CL_GetSnapshot(snapshotNumber, snapshot);
		if (!success)
		{
			Com_FuncPrinf("snapshot number outside of backup buffer\n");
			return qfalse;
		}
		return qtrue;
	}

	if (snapshotNumber > cl.snap.messageNum + 1)
	{
		Com_FuncPrinf("FIXME CL_PeekSnapshot  %d >  cl.snap.messageNum + 1 (%d)\n", snapshotNumber, cl.snap.messageNum);
		return qfalse; // FIXME:
	}

	parseEntitiesNumOrig = cl.parseEntitiesNum;
	lastPacketTimeOrig   = clc.lastPacketTime;
	// CL_ReadDemoMessage()
	origPosition = FS_FTell(clc.demo.file);

	if (origPosition < 0)
	{
		// FS_FTell prints the warning ...
		return qfalse;
	}

	currentSnapNum = cl.snap.messageNum;

	for (j = 0; j < snapshotNumber - currentSnapNum; j++)
	{
		// get the sequence number
		Com_Memset(buffer, 0, sizeof(buffer));
		r = FS_Read(&buffer, 4, clc.demo.file);
		if (r != 4)
		{
			Com_FuncPrinf("couldn't read sequence number\n");
			(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
			clc.lastPacketTime  = lastPacketTimeOrig;
			cl.parseEntitiesNum = parseEntitiesNumOrig;
			return qfalse;
		}
		//serverMessageSequence = LittleLong(*((int *)buffer));

		// init the message
		Com_Memset(&buf, 0, sizeof(msg_t));
		MSG_Init(&buf, bufData, sizeof(bufData));

		// get the length
		r = FS_Read(&buf.cursize, 4, clc.demo.file);
		if (r != 4)
		{
			Com_FuncPrinf("couldn't get length\n");
			(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
			clc.lastPacketTime  = lastPacketTimeOrig;
			cl.parseEntitiesNum = parseEntitiesNumOrig;
			return qfalse;
		}

		buf.cursize = LittleLong(buf.cursize);
		if (buf.cursize == -1)
		{
			Com_FuncPrinf("buf.cursize == -1\n");
			(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
			clc.lastPacketTime  = lastPacketTimeOrig;
			cl.parseEntitiesNum = parseEntitiesNumOrig;
			return qfalse;
		}

		if (buf.cursize > buf.maxsize)
		{
			Com_FuncDrop("demoMsglen > MAX_MSGLEN");
		}

		r = FS_Read(buf.data, buf.cursize, clc.demo.file);
		if (r != buf.cursize)
		{
			Com_FuncPrinf("Demo file was truncated.\n");
			(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
			clc.lastPacketTime  = lastPacketTimeOrig;
			cl.parseEntitiesNum = parseEntitiesNumOrig;
			return qfalse;
		}

		clc.lastPacketTime = cls.realtime;
		buf.readcount      = 0;

		MSG_Bitstream(&buf);
		// get the reliable sequence acknowledge number
		MSG_ReadLong(&buf);

		// parse the message
		while (qtrue)
		{
			if (buf.readcount > buf.cursize)
			{
				Com_FuncDrop("read past end of server message");
			}

			cmd = MSG_ReadByte(&buf);

			if (cmd == svc_EOF)
			{
				break;
			}
			success = qfalse;

			switch (cmd)
			{
			default:
				Com_FuncDrop("Illegible server message");
			case svc_nop:
				break;
			case svc_serverCommand:
				MSG_ReadLong(&buf);  // seq
				//s = MSG_ReadString(&buf);
				MSG_ReadString(&buf);
				break;
			case svc_gamestate:
				Com_FuncPrinf("FIXME gamestate\n");
				goto alldone;
			case svc_snapshot:
				// TODO: changed this check if it works
				CL_ParseSnapshot(&buf);
				if (cl.snap.valid)
				{
					success = qtrue;
				}
				break;
			case svc_download:
				Com_FuncPrinf("FIXME download\n");
				goto alldone;
			}
		}

alldone:

		if (!success)
		{
			Com_FuncPrinf("failed\n");
			(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
			clc.lastPacketTime  = lastPacketTimeOrig;
			cl.parseEntitiesNum = parseEntitiesNumOrig;
			return success;
		}

		// FIXME other ents not supported yet

		// if the entities in the frame have fallen out of their
		// circular buffer, we can't return it
		if (cl.parseEntitiesNum - clSnap->parseEntitiesNum >= MAX_PARSE_ENTITIES)
		{
			Com_FuncPrinf("cl.parseEntitiesNum - clSnap->parseEntitiesNum >= MAX_PARSE_ENTITIES");
			(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
			clc.lastPacketTime  = lastPacketTimeOrig;
			cl.parseEntitiesNum = parseEntitiesNumOrig;
			return qtrue;  // FIXME if you fix other ents
		}

		// write the snapshot
		snapshot->snapFlags             = clSnap->snapFlags;
		snapshot->serverCommandSequence = clSnap->serverCommandNum;
		snapshot->ping                  = clSnap->ping;
		snapshot->serverTime            = clSnap->serverTime;
		Com_Memcpy(snapshot->areamask, clSnap->areamask, sizeof(snapshot->areamask));
		snapshot->ps = clSnap->ps;
		count        = clSnap->numEntities;

		if (count > MAX_ENTITIES_IN_SNAPSHOT)
		{
			Com_FuncPrinf("truncated %i entities to %i\n", count, MAX_ENTITIES_IN_SNAPSHOT);
			count = MAX_ENTITIES_IN_SNAPSHOT;
		}

		snapshot->numEntities = count;
		for (i = 0; i < count; i++)
		{
			snapshot->entities[i] = cl.parseEntities[(clSnap->parseEntitiesNum + i) & (MAX_PARSE_ENTITIES - 1)];
		}
	}

	(void) FS_Seek(clc.demo.file, origPosition, FS_SEEK_SET);
	clc.lastPacketTime  = lastPacketTimeOrig;
	cl.parseEntitiesNum = parseEntitiesNumOrig;
	// TODO: configstring changes and server commands!!!

	return qtrue;
}

/**
 * @brief CL_DemoFastForward
 * @param[in] wantedTime
 */
static void CL_DemoFastForward(double wantedTime)
{
	int loopCount, cmd;

	(void)loopCount; // only read by DEMODEBUG (empty without ETLEGACY_DEBUG)

	if (cls.state < CA_CONNECTED)
	{
		return;
	}

	if (wantedTime >= di.lastServerTime)
	{
		return;
	}

	DEMODEBUG("fast_forward %f\n", wantedTime);

	if (wantedTime >= (double)cl.serverTime  &&  wantedTime < (double)cl.snap.serverTime)
	{
		cl.serverTime      = (int)(floor(wantedTime));
		cls.realtime       = (int)(floor(wantedTime));
		di.Overf           = wantedTime - floor(wantedTime);
		cl.serverTimeDelta = 0;
		return;
	}

	if (wantedTime < (double)cl.snap.serverTime)
	{
		Com_FuncPrinf("This should not happen %f < %d\n", wantedTime, cl.snap.serverTime);
		return;
	}

	if (wantedTime > (double)di.lastServerTime)
	{
		Com_FuncPrinf("would seek past end of demo (%f > %d)\n", wantedTime, di.lastServerTime);
		return;
	}

	S_StopAllSounds();

	DEMODEBUG("fastfowarding from %f to %f\n", (double)cl.serverTime + di.Overf, wantedTime);

	if (clc.lastExecutedServerCommand + 1 <= clc.serverCommandSequence - MAX_RELIABLE_COMMANDS ||
	    clc.lastExecutedServerCommand == 0)
	{
		clc.lastExecutedServerCommand = clc.serverCommandSequence;
	}

	loopCount = 0;
	cmd       = clc.lastExecutedServerCommand;

	while ((double)cl.snap.serverTime <= wantedTime)
	{
		DEMODEBUG("Servertime: %d wanted time %lf\n", cl.snap.serverTime, wantedTime);

		CL_ReadDemoMessage();

		while (clc.lastExecutedServerCommand < clc.serverCommandSequence)
		{
			CL_GetServerCommand(clc.lastExecutedServerCommand + 1);
		}

		// if we are about to go over command buffer let cgame execute them and then continue
		if (cmd + MAX_RELIABLE_COMMANDS - 10 <= clc.lastExecutedServerCommand)
		{
			VM_Call(cgvm, CG_DRAW_ACTIVE_FRAME, cl.snap.serverTime, 0, clc.demo.playing);
			S_StopAllSounds();
			cmd = clc.lastExecutedServerCommand;
		}

		loopCount++;
	}

	DEMODEBUG("read %d demo messages, cl.snap.serverTime %d, wantedTime %f\n", loopCount, cl.snap.serverTime, wantedTime);

	cl.serverTime      = (int)(floor(wantedTime));
	cls.realtime       = (int)(floor(wantedTime));
	clc.lastPacketTime = cls.realtime;
	di.Overf           = wantedTime - floor(wantedTime);
	cl.serverTimeDelta = 0;

	if (cl_freezeDemo->integer)
	{
		demoPauseTime = cls.realtime;
	}

	// TODO: fix this
	//VM_Call(cgvm, CG_TIME_CHANGE, cl.serverTime, (int)(Overf * SUBTIME_RESOLUTION));

	di.seeking                        = qtrue;
	di.firstNonDeltaMessageNumWritten = -1;
}

/**
 * @brief CL_RewindDemo
 * @param[in] wantedTime
 */
static void CL_RewindDemo(double wantedTime)
{
	int             i;
	rewindBackups_t *rb;

	if (!CL_CgameDemoToolsSupported())
	{
		Com_FuncPrinf("Rewind is only supported on %s mod, sorry\n", DEFAULT_MODGAME);
		return;
	}

	if (wantedTime < (double)di.firstServerTime)
	{
		wantedTime = di.firstServerTime;
	}

	if (!rewindBackups[0].valid || di.snapCount == 0)
	{
		CL_DemoFastForward(wantedTime);
		return;
	}

	rb = NULL;
	for (i = di.snapCount - 1; i >= 0; i--)
	{
		rb = &rewindBackups[i];
		// go back a second before wanted time in order to have snapshot backups available for screen matching
		if ((double)rb->cl.snap.serverTime < wantedTime - 1000.0)
		{
			break;
		}
	}
	if (rb == NULL || i < 0)
	{
		if (rb == NULL)
		{
			Com_FuncPrinf("FIXME rewind couldn't find valid snap  rb:%p  i:%d  rb serverTime %d   wanted %f\n", (void *)rb, i, rewindBackups[0].cl.snap.serverTime, wantedTime);
		}
		rb = &rewindBackups[0];
		i  = 0;
	}

	DEMODEBUG("seeking to index %d %d   cl.serverTime:%d  cl.snap.serverTime:%d, new clc.lastExecutedServercommand %d  clc.serverCommandSequence %d\n", i, rb->seekPoint, cl.serverTime, cl.snap.serverTime, rb->clc.lastExecutedServerCommand, rb->clc.serverCommandSequence);
	(void) FS_Seek(clc.demo.file, rb->seekPoint, FS_SEEK_SET);

	// TODO: take a look at these hacks
	di.numSnaps  = rb->numSnaps;
	di.snapCount = i + 1;

	Com_Memcpy(&cl, &rb->cl, sizeof(clientActive_t));
	Com_Memcpy(&clc, &rb->clc, sizeof(clientConnection_t));
	Com_Memcpy(&cls, &rb->cls, sizeof(clientStatic_t));
	di.Overf = 0;

	// TODO: this is a hack to set the state to something valid
	cls.state        = CA_ACTIVE;
	cls.keyCatchers |= KEYCATCH_CGAME;

	CL_DemoFastForward(wantedTime);
}

/**
 * @brief CL_DemoSeekMs
 * @param[in] ms
 * @param[in] exactServerTime
 */
static void CL_DemoSeekMs(double ms, int exactServerTime)  // server time in milliseconds
{
	double wantedTime;

	if (!clc.demo.playing)
	{
		Com_FuncPrinf("not playing demo can't seek\n");
		return;
	}

	wantedTime = ms;

	if (exactServerTime > 0)
	{
		wantedTime = exactServerTime;
	}

	DEMODEBUG("seek want %f\n", wantedTime);

	if (wantedTime > (double)cl.serverTime + di.Overf)
	{
		CL_DemoFastForward(wantedTime);
	}
	else
	{
		CL_RewindDemo(wantedTime);
	}
}

/**
 * @brief CL_ParseDemoSnapShotSimple
 * @param[in] msg
 */
static void CL_ParseDemoSnapShotSimple(msg_t *msg)
{
	int          len;
	clSnapshot_t *old;
	clSnapshot_t newSnap;
	int          deltaNum;
	int          oldMessageNum;
	int          i, packetNum;

	Com_Memset(&newSnap, 0, sizeof(newSnap));
	newSnap.serverCommandNum = clc.serverCommandSequence;
	newSnap.serverTime       = MSG_ReadLong(msg);
	newSnap.messageNum       = clc.serverMessageSequence;
	deltaNum                 = MSG_ReadByte(msg);
	if (!deltaNum)
	{
		newSnap.deltaNum = -1;
	}
	else
	{
		newSnap.deltaNum = newSnap.messageNum - deltaNum;
	}
	newSnap.snapFlags = MSG_ReadByte(msg);

	if (newSnap.deltaNum <= 0)
	{
		newSnap.valid = qtrue;      // uncompressed frame
		old           = NULL;
	}
	else
	{
		old = &cl.snapshots[newSnap.deltaNum & PACKET_MASK];
		if (!old->valid)
		{
			// should never happen
			Com_FuncPrinf("Delta from invalid frame (not supposed to happen!).\n");
		}
		else if (old->messageNum != newSnap.deltaNum)
		{
			// The frame that the server did the delta from
			// is too old, so we can't reconstruct it properly.
			Com_FuncPrinf("Delta frame too old.\n");
		}
		else if (cl.parseEntitiesNum - old->parseEntitiesNum > MAX_PARSE_ENTITIES - 128)
		{
			Com_FuncPrinf("Delta parseEntitiesNum too old.\n");
		}
		else
		{
			newSnap.valid = qtrue;  // valid delta parse
		}
	}

	// read areamask
	len = MSG_ReadByte(msg);

	if (len > sizeof(newSnap.areamask))
	{
		Com_FuncDrop("Invalid size %d for areamask.", len);
	}

	MSG_ReadData(msg, &newSnap.areamask, len);

	if (old)
	{
		MSG_ReadDeltaPlayerstate(msg, &old->ps, &newSnap.ps);
	}
	else
	{
		MSG_ReadDeltaPlayerstate(msg, NULL, &newSnap.ps);
	}

	// read packet entities
	CL_ParsePacketEntities(msg, old, &newSnap);

	// if not valid, dump the entire thing now that it has
	// been properly read
	if (!newSnap.valid)
	{
		return;
	}

	// clear the valid flags of any snapshots between the last
	// received and this one, so if there was a dropped packet
	// it won't look like something valid to delta from next
	// time we wrap around in the buffer
	oldMessageNum = cl.snap.messageNum + 1;

	if (newSnap.messageNum - oldMessageNum >= PACKET_BACKUP)
	{
		oldMessageNum = newSnap.messageNum - (PACKET_BACKUP - 1);
	}
	for (; oldMessageNum < newSnap.messageNum; oldMessageNum++)
	{
		cl.snapshots[oldMessageNum & PACKET_MASK].valid = qfalse;
	}

	// copy to the current good spot
	cl.snap      = newSnap;
	cl.snap.ping = 999;
	// calculate ping time
	for (i = 0; i < PACKET_BACKUP; i++)
	{
		packetNum = (clc.netchan.outgoingSequence - 1 - i) & PACKET_MASK;
		if (cl.snap.ps.commandTime >= cl.outPackets[packetNum].p_serverTime)
		{
			cl.snap.ping = cls.realtime - cl.outPackets[packetNum].p_realtime;
			break;
		}
	}
	// save the frame off in the backup array for later delta comparisons
	cl.snapshots[cl.snap.messageNum & PACKET_MASK] = cl.snap;
	cl.newSnapshots                                = qtrue;
}

/**
 * @brief Do very shallow parse of the demo (could be extended) just to get times and snapshot count
 */
static void CL_ParseDemo(void)
{
	int tstart   = 0;
	int demofile = 0;

	// Reset our demo data
	Com_Memset(&di, 0, sizeof(di));

	// Parse start
	di.gameStartTime = -1;
	di.gameEndTime   = -1;
	(void) FS_Seek(clc.demo.file, 0, FS_SEEK_SET);
	tstart = Sys_Milliseconds();

	while (qtrue)
	{
		int   r;
		msg_t buf;
		msg_t *msg;
		byte  bufData[MAX_MSGLEN];
		int   s;
		int   cmd;

		di.demoPos = FS_FTell(clc.demo.file);

		// get the sequence number
		r = FS_Read(&s, 4, clc.demo.file);
		if (r != 4)
		{
			CL_DemoCompleted();
			return;
		}

		clc.serverMessageSequence = LittleLong(s);

		// init the message
		MSG_Init(&buf, bufData, sizeof(bufData));

		// get the length
		r = FS_Read(&buf.cursize, 4, clc.demo.file);

		if (r != 4)
		{
			break;
		}

		buf.cursize = LittleLong(buf.cursize);
		if (buf.cursize == -1)
		{
			break;
		}

		if (buf.cursize > buf.maxsize)
		{
			Com_FuncPrinf("demoMsglen > MAX_MSGLEN");
			break;
		}

		r = FS_Read(buf.data, buf.cursize, clc.demo.file);
		if (r != buf.cursize)
		{
			Com_FuncPrinf("Demo file was truncated.\n");
			break;
		}

		clc.lastPacketTime = cls.realtime;
		buf.readcount      = 0;

		// parse
		msg = &buf;
		MSG_Bitstream(msg);

		// get the reliable sequence acknowledge number
		clc.reliableAcknowledge = MSG_ReadLong(msg);

		if (clc.reliableAcknowledge < clc.reliableSequence - MAX_RELIABLE_COMMANDS)
		{
			clc.reliableAcknowledge = clc.reliableSequence;
		}

		// parse the message
		while (qtrue)
		{
			if (msg->readcount > msg->cursize)
			{
				Com_FuncDrop("read past end of server message");
			}

			cmd = MSG_ReadByte(msg);

			if (cmd == svc_EOF)
			{
				break;
			}

			// other commands
			switch (cmd)
			{
			default:
				Com_FuncDrop("Illegible server message %d", cmd);
			case svc_nop:
				break;
			case svc_serverCommand:
				MSG_ReadLong(msg);
				MSG_ReadString(msg);
				break;
			case svc_gamestate:
				clc.serverCommandSequence = MSG_ReadLong(msg);
				cl.gameState.dataCount    = 1;
				while (qtrue)
				{
					int  csnum, cmd2;
					char *cs;

					cmd2 = MSG_ReadByte(msg);

					if (cmd2 == svc_EOF)
					{
						break;
					}
					if (cmd2 == svc_configstring)
					{
						csnum = MSG_ReadShort(msg);
						cs    = MSG_ReadBigString(msg);

						if (csnum == CS_SYSTEMINFO)
						{
							cl.sv_fps = Q_atoi(Info_ValueForKey(cs, "sv_fps"));

							// fallback to default engine sv_fps
							if (!cl.sv_fps)
							{
								cl.sv_fps = DEFAULT_SV_FPS;
							}
						}
					}
					else if (cmd2 == svc_baseline)
					{
						entityState_t s1, s2;
						Com_Memset(&s1, 0, sizeof(s1));
						Com_Memset(&s2, 0, sizeof(s2));
						MSG_ReadBits(msg, GENTITYNUM_BITS);
						MSG_ReadDeltaEntity(msg, &s1, &s2, 0);
					}
					else
					{
						Com_FuncDrop("bad command byte");
					}
				}
				MSG_ReadLong(msg);
				MSG_ReadLong(msg);
				break;
			case svc_snapshot:
				CL_ParseDemoSnapShotSimple(msg);
				break;
			case svc_download:
				MSG_ReadShort(msg);

				break;
			}
		}

		if (!cl.snap.valid)
		{
			Com_FuncPrinf("!cl.snap.valid\n");
			continue;
		}

		if (cl.snap.serverTime < cl.oldFrameServerTime)
		{
			// ignore snapshots that don't have entities
			if (cl.snap.snapFlags & SNAPFLAG_NOT_ACTIVE)
			{
				continue;
			}
			cls.state = CA_ACTIVE;

			// set the timedelta so we are exactly on this first frame
			cl.serverTimeDelta = cl.snap.serverTime - cls.realtime;
			cl.oldServerTime   = cl.snap.serverTime;

			clc.demo.timedemo.timeBaseTime = cl.snap.serverTime;
		}
		cl.oldFrameServerTime = cl.snap.serverTime;

		if (cl.newSnapshots)
		{
			CL_AdjustTimeDelta();
		}

		di.lastServerTime = cl.snap.serverTime;
		if (di.firstServerTime == 0)
		{
			di.firstServerTime = cl.snap.serverTime;
			Com_FuncPrinf("firstServerTime %d\n", di.firstServerTime);
		}

		di.snapsInDemo++;
	}

	Com_FuncPrinf("Snaps in demo: %i\n", di.snapsInDemo);
	Com_FuncPrinf("last serverTime %d   total %f minutes\n", cl.snap.serverTime, (cl.snap.serverTime - di.firstServerTime) / 1000.0 / 60.0);
	Com_FuncPrinf("parse time %f seconds\n", (double)(Sys_Milliseconds() - tstart) / 1000.0);
	(void) FS_Seek(clc.demo.file, 0, FS_SEEK_SET);
	clc.demo.playing = qfalse;
	demofile         = clc.demo.file;
	CL_ClearState();
	Com_Memset(&clc, 0, sizeof(clc));
	Com_ClearDownload();
	clc.demo.file            = demofile;
	cls.state                = CA_DISCONNECTED;
	cl_connectedToPureServer = qfalse;

	dpi.firstTime = di.firstServerTime;
	dpi.lastTime  = di.lastServerTime;
}

/**
 * @brief CL_FreeDemoPoints
 */
void CL_FreeDemoPoints(void)
{
	if (rewindBackups)
	{
		Com_Dealloc(rewindBackups);
		rewindBackups = NULL;
	}
}

/**
 * @brief A mod switched the demo tools on (the CG_DEMO_TOOLS trap with a
 * matching version, while its cgame starts): rewind points are recorded
 * from the demo's first snapshot on
 */
void CL_DemoToolsActivated(void)
{
	if (clc.demo.playing && !rewindBackups)
	{
		CL_AllocateDemoPoints();
	}
}

/**
 * @brief CL_AllocateDemoPoints
 */
void CL_AllocateDemoPoints(void)
{
	// only legacy mod supports rewinding, don't try to allocate anything if we're not running it
	if (!CL_CgameDemoToolsSupported())
	{
		return;
	}

	CL_FreeDemoPoints();

	maxRewindBackups = cl_maxRewindBackups->integer;
	if (maxRewindBackups <= 0)
	{
		maxRewindBackups = MAX_REWIND_BACKUPS;
	}

	rewindBackups = (rewindBackups_t *)Com_Allocate(sizeof(rewindBackups_t) * maxRewindBackups);
	if (!rewindBackups)
	{
		Com_FuncError("couldn't allocate %.2f MB for rewind backups\n", MEGABYTES(sizeof(rewindBackups_t) * maxRewindBackups));
	}
	Com_FuncPrinf("allocated %.2f MB for rewind backups\n", MEGABYTES(sizeof(rewindBackups_t) * maxRewindBackups));
	Com_Memset(rewindBackups, 0, sizeof(rewindBackups_t) * maxRewindBackups);
}

#endif

/*
=======================================================================
CLIENT SIDE DEMO RECORDING
=======================================================================
*/

/**
 * @brief Dumps the current net message, prefixed by the length
 * @param[in] msg
 * @param[in] headerBytes
 */
void CL_WriteDemoMessage(msg_t *msg, int headerBytes)
{
	int len, swlen;

	// write the packet sequence
	len   = clc.serverMessageSequence;
	swlen = LittleLong(len);
	(void) FS_Write(&swlen, 4, clc.demo.file);

	// skip the packet sequencing information
	len   = msg->cursize - headerBytes;
	swlen = LittleLong(len);
	(void) FS_Write(&swlen, 4, clc.demo.file);
	(void) FS_Write(msg->data + headerBytes, len, clc.demo.file);
}

/**
 * @brief Stop recording a demo
 */
void CL_StopRecord_f(void)
{
	int len;

	if (!clc.demo.recording)
	{
		Com_FuncPrinf("Not recording a demo.\n");
		return;
	}

	// finish up
	len = -1;
	(void) FS_Write(&len, 4, clc.demo.file);
	(void) FS_Write(&len, 4, clc.demo.file);
	FS_FCloseFile(clc.demo.file);
	clc.demo.file = 0;

	clc.demo.recording = qfalse;
	Cvar_Set("cl_demorecording", "0");
	Cvar_Set("cl_demofilename", "");
	Cvar_Set("cl_demooffset", "0");
	Com_FuncPrinf("Stopped demo.\n");
}

/**
 * @brief CL_DemoFilename
 * @param[in] number
 * @param[in] fileName
 */
void CL_DemoFilename(int number, char *fileName)
{
	if (number < 0 || number > 9999)
	{
		Com_sprintf(fileName, MAX_OSPATH, "demo9999");
		return;
	}

	Com_sprintf(fileName, MAX_OSPATH, "demo%04i", number);
}

static char demoName[MAX_OSPATH];        // compiler bug workaround

/**
 * @brief Begins recording a demo from the current position
 */
void CL_Record_f(void)
{
	char name[MAX_OSPATH];
	char *s;

	if (Cmd_Argc() > 2)
	{
		Com_FuncPrinf("record <demoname>\n");
		return;
	}

	if (clc.demo.recording)
	{
		Com_FuncPrinf("Already recording.\n");
		return;
	}

	if (cls.state != CA_ACTIVE)
	{
		Com_FuncPrinf("You must be in a level to record.\n");
		return;
	}

	if (Cmd_Argc() == 2)
	{
		s = Cmd_Argv(1);
		Q_strncpyz(demoName, s, sizeof(demoName));
		Com_sprintf(name, sizeof(name), "demos/%s.%s%d", demoName, DEMOEXT, PROTOCOL_VERSION);
	}
	else
	{
		int number, len;

		// scan for a free demo name
		for (number = 0; number <= 9999; number++)
		{
			CL_DemoFilename(number, demoName);
			Com_sprintf(name, sizeof(name), "demos/%s.%s%d", demoName, DEMOEXT, PROTOCOL_VERSION);

			len = FS_ReadFile(name, NULL);
			if (len <= 0)
			{
				break;  // file doesn't exist
			}
		}
	}

	CL_Record(name);
}

/**
 * @brief CL_Record
 * @param[in] name
 */
void CL_Record(const char *name)
{
	int           i;
	msg_t         buf;
	byte          bufData[MAX_MSGLEN];
	entityState_t *ent;
	entityState_t nullstate;
	char          *s;
	int           len;

	// open the demo file
	Com_FuncPrinf("Recording to %s.\n", name);
	clc.demo.file = FS_FOpenFileWrite(name);
	if (!clc.demo.file)
	{
		Com_FuncPrinf("ERROR: couldn't open.\n");
		return;
	}

	clc.demo.recording = qtrue;
	Cvar_Set("cl_demorecording", "1");    // fretn
	Q_strncpyz(clc.demo.demoName, demoName, sizeof(clc.demo.demoName));
	Cvar_Set("cl_demofilename", clc.demo.demoName);    // bani
	Cvar_Set("cl_demooffset", "0");    // bani

	// don't start saving messages until a non-delta compressed message is received
	clc.demo.waiting = qtrue;

	// write out the gamestate message
	MSG_Init(&buf, bufData, sizeof(bufData));
	MSG_Bitstream(&buf);

	// NOTE: all server->client messages now acknowledge
	MSG_WriteLong(&buf, clc.reliableSequence);

	MSG_WriteByte(&buf, svc_gamestate);
	MSG_WriteLong(&buf, clc.serverCommandSequence);

	// configstrings
	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!cl.gameState.stringOffsets[i])
		{
			continue;
		}
		s = cl.gameState.stringData + cl.gameState.stringOffsets[i];
		MSG_WriteByte(&buf, svc_configstring);
		MSG_WriteShort(&buf, i);
		MSG_WriteBigString(&buf, s);
	}

	// baselines
	Com_Memset(&nullstate, 0, sizeof(nullstate));
	for (i = 0; i < MAX_GENTITIES; i++)
	{
		ent = &cl.entityBaselines[i];
		if (!ent->number)
		{
			continue;
		}
		MSG_WriteByte(&buf, svc_baseline);
		MSG_WriteDeltaEntity(&buf, &nullstate, ent, qtrue);
	}

	MSG_WriteByte(&buf, svc_EOF);

	// finished writing the gamestate stuff

	// write the client num
	MSG_WriteLong(&buf, clc.clientNum);
	// write the checksum feed
	MSG_WriteLong(&buf, clc.checksumFeed);

	// finished writing the client packet
	MSG_WriteByte(&buf, svc_EOF);

	// write it to the demo file
	len = LittleLong(clc.serverMessageSequence - 1);
	(void) FS_Write(&len, 4, clc.demo.file);

	len = LittleLong(buf.cursize);
	(void) FS_Write(&len, 4, clc.demo.file);
	(void) FS_Write(buf.data, buf.cursize, clc.demo.file);

	// the rest of the demo file will be copied from net messages
}

/*
=======================================================================
CLIENT SIDE DEMO PLAYBACK
=======================================================================
*/

/**
 * @brief CL_DemoCleanUp
 */
void CL_DemoCleanUp(void)
{
	if (clc.demo.file)
	{
		FS_FCloseFile(clc.demo.file);
		clc.demo.file = 0;
	}

#if NEW_DEMOFUNC
	CL_FreeDemoPoints();
#endif
}

/**
 * @brief CL_CompareFrametimes
 */
static int CL_CompareFrametimes(const void *a, const void *b)
{
	const uint16_t arg1 = *(const uint16_t *)a;
	const uint16_t arg2 = *(const uint16_t *)b;

	if (arg1 > arg2)
	{
		return 1;
	}
	else if (arg2 > arg1)
	{
		return -1;
	}
	else
	{
		return 0;
	}
}

/**
 * @brief CL_TimedemoResults
 */
static void CL_TimedemoResults(void)
{
	int      i, time, numSampledFrames;
	uint16_t sortedFrametimes[MAX_TIMEDEMO_FRAMES];
	int      onePercentIdx, pointOnePercentIdx;
	float    fps, minFps, maxFps;
	char     onePercent[8], pointOnePercent[8];
	int      desiredFrametime, numOptimalFrames;

	// FIXME: this is the total time for the playback - for scenarios where we
	// wrap around the frametime buffer, this is no longer a realistic time measurement
	// to calculate average fps from, as we have less frametime samples than what the
	// actual demo runtime was. The buffer holds ~3.6h of frames though, so this is
	// highly unlikely to ever happen.
	time = Sys_Milliseconds() - clc.demo.timedemo.timeStart;

	if (time <= 0)
	{
		return;
	}

	// timeFrames gets incremented before we get here, but we never have a chance to measure the frametime
	// since the playback ends, therefore scrap the last frame entirely as it never gets stored
	// the writer uses a circular buffer, so don't let this be higher than the buffer size
	numSampledFrames = MIN(clc.demo.timedemo.timeFrames - 1, MAX_TIMEDEMO_FRAMES);

	if (numSampledFrames <= 0)
	{
		Com_Printf("Not enough frames recorded to produce timedemo results.\n");
		return;
	}

	fps = numSampledFrames * 1000.0f / time;

	Com_Memcpy(sortedFrametimes, clc.demo.timedemo.frametime, numSampledFrames * sizeof(uint16_t));
	qsort(sortedFrametimes, numSampledFrames, sizeof(uint16_t), CL_CompareFrametimes);

	minFps = 1000.0f / sortedFrametimes[numSampledFrames - 1];
	maxFps = 1000.0f / sortedFrametimes[0];

	// filter out potential 0ms anomalies for maxfps
	if (sortedFrametimes[0] == 0)
	{
		for (i = 0; i < numSampledFrames; i++)
		{
			if (sortedFrametimes[i] != 0)
			{
				maxFps = 1000.0f / sortedFrametimes[i];
				break;
			}
		}
	}

	onePercentIdx = (int)(0.01f * numSampledFrames);

	// make sure we have enough total frames to display 1% lows
	if (onePercentIdx)
	{
		float totalFrametime = 0;

		for (i = numSampledFrames - onePercentIdx; i < numSampledFrames; i++)
		{
			totalFrametime += sortedFrametimes[i];
		}

		Com_sprintf(onePercent, sizeof(onePercent), "%3.2f", 1000.0f * onePercentIdx / totalFrametime);
	}

	pointOnePercentIdx = (int)(0.001f * numSampledFrames);

	// make sure we have enough total frames to display 0.1% lows
	if (pointOnePercentIdx)
	{
		float totalFrametime = 0;

		for (i = numSampledFrames - pointOnePercentIdx; i < numSampledFrames; i++)
		{
			totalFrametime += sortedFrametimes[i];
		}

		Com_sprintf(pointOnePercent, sizeof(pointOnePercent), "%3.2f", 1000.0f * pointOnePercentIdx / totalFrametime);
	}

	desiredFrametime = 1000 / Cvar_VariableIntegerValue("com_maxfps");
	numOptimalFrames = 0;

	for (i = 0; i < numSampledFrames; i++)
	{
		if (sortedFrametimes[i] > desiredFrametime)
		{
			break;
		}

		numOptimalFrames++;
	}

	Com_Printf("\n----- Benchmark results -----\n");
	Com_Printf("\n%-18s %3.2f sec\n%-18s %i\n%-18s %3.2f\n%-18s %3.2f\n%-18s %3.2f\n%-18s %s\n%-18s %s\n%-18s %3.2f pct\n",
	           "Time elapsed:", time / 1000.0f,
	           "Total frames:", clc.demo.timedemo.timeFrames - 1,
	           "Minimum fps:", minFps,
	           "Maximum fps:", maxFps,
	           "Average fps:", fps,
	           "1 pct. lows:", onePercentIdx ? onePercent : "--",
	           "0.1 pct. lows:", pointOnePercentIdx ? pointOnePercent : "--",
	           "Stability:", (float)numOptimalFrames / (float)numSampledFrames * 100.0f);
	Com_Printf("\n-----------------------------\n\n");
}


#if NEW_DEMOFUNC
static qboolean demoClipDemoEnded;      ///< the demo ran out during the clip
#endif

/**
 * @brief CL_DemoCompleted
 */
void CL_DemoCompleted(void)
{
#if NEW_DEMOFUNC
	demoClipDemoEnded = qtrue;
	CL_FreeDemoPoints();
#endif

	if (cl_timedemo && cl_timedemo->integer)
	{
		CL_TimedemoResults();

		// reset timedemo only if benchmark command forcibly enabled it
		if (cls.benchmarking && cls.resetTimedemoCvar)
		{
			Cvar_Set("timedemo", "0");
		}

		cls.benchmarking      = qfalse;
		cls.resetTimedemoCvar = qfalse;
	}

	if (CL_VideoRecording())
	{
		Cmd_ExecuteString("stopvideo");
	}

	if (clc.waverecording)
	{
		CL_WriteWaveClose();
		clc.waverecording = qfalse;
	}

	CL_Disconnect(qtrue);
	CL_NextDemo();
}

/**
 * @brief CL_DemoRun
 */
void CL_DemoRun(void)
{
#if NEW_DEMOFUNC
	int        loopCount = -1;
	int        startTime;
	static int lastTime = -1;

	(void)loopCount; // only read by DEMODEBUG (empty without ETLEGACY_DEBUG)
#endif

	// if we are playing a demo back, we can just keep reading
	// messages from the demo file until the cgame definately
	// has valid snapshots to interpolate between

	// a timedemo will always use a deterministic set of time samples
	// no matter what speed machine it is run on,
	// while a normal demo may have different time samples
	// each time it is played back
	if (cl_timedemo->integer)
	{
		if (!clc.demo.timedemo.timeStart)
		{
			clc.demo.timedemo.timeStart = Sys_Milliseconds();
		}

		clc.demo.timedemo.timeFrames++;
		cl.serverTime = clc.demo.timedemo.timeBaseTime + clc.demo.timedemo.timeFrames * 50;
	}

	if (cl_freezeDemo->integer)
	{
		return;
	}

#if NEW_DEMOFUNC
	startTime = cl.snap.serverTime;
#endif  // NEW_DEMOFUNC

	while (cl.serverTime >= cl.snap.serverTime)
	{
		// feed another message, which should change the contents of cl.snap
		CL_ReadDemoMessage();

#if NEW_DEMOFUNC
		loopCount++;
		DEMODEBUG("cl.serverTime >= cl.snap.serverTime   %d  %d  %d\n", cl.serverTime, cl.snap.serverTime, loopCount);

		if (cls.state == CA_ACTIVE  &&  cl.serverTime > cl.snap.serverTime)
		{
			if (com_timescale->value > 1.0f)
			{
				if (startTime == cl.snap.serverTime || lastTime == cl.snap.serverTime)
				{  // offline demo
					lastTime         = cl.snap.serverTime;
					cl.oldServerTime = lastTime;
					continue;
				}
				else
				{
					if (cl.serverTime > cl.snap.serverTime)
					{
						cl.serverTime      = cl.snap.serverTime;
						cls.realtime       = cl.snap.serverTime;
						cl.serverTimeDelta = 0;
						cl.oldServerTime   = lastTime;
					}
				}
			}
		}
#endif  // NEW_DEMOFUNC
		if (cls.state != CA_ACTIVE)
		{
			Cvar_Set("timescale", "1");
			return;     // end of demo
		}
	}
}

/**
 * @brief CL_ReadDemoMessage
 */
void CL_ReadDemoMessage(void)
{
	int   r;
	msg_t buf;
	byte  bufData[MAX_MSGLEN];
	int   s;

	if (!clc.demo.file)
	{
		CL_DemoCompleted();
		return;
	}

#if NEW_DEMOFUNC
	di.numSnaps++;

	if (di.snapCount < maxRewindBackups &&
	    ((!di.gotFirstSnap  &&  !(cls.state >= CA_CONNECTED && cls.state < CA_PRIMED))
	     || (di.gotFirstSnap  &&  di.numSnaps % (di.snapsInDemo / maxRewindBackups) == 0)))
	{
		rewindBackups_t *rb;

		if (!di.skipSnap)
		{
			// first snap triggers loading screen when rewinding
			di.skipSnap = qtrue;
			goto keep_reading;
		}

		di.gotFirstSnap = qtrue;
		rb              = &rewindBackups[di.snapCount];

		if (!rb->valid)
		{
			rb->valid     = qtrue;
			rb->numSnaps  = di.numSnaps;
			rb->seekPoint = FS_FTell(clc.demo.file);

			Com_Memcpy(&rb->cl, &cl, sizeof(clientActive_t));
			Com_Memcpy(&rb->clc, &clc, sizeof(clientConnection_t));
			Com_Memcpy(&rb->cls, &cls, sizeof(clientStatic_t));
		}
		di.snapCount++;
	}

keep_reading:

#endif

	// get the sequence number
	r = FS_Read(&s, 4, clc.demo.file);
	if (r != 4)
	{
		CL_DemoCompleted();
		return;
	}

	clc.serverMessageSequence = LittleLong(s);

	// init the message
	MSG_Init(&buf, bufData, sizeof(bufData));

	// get the length
	r = FS_Read(&buf.cursize, 4, clc.demo.file);

	if (r != 4)
	{
		CL_DemoCompleted();
		return;
	}
	buf.cursize = LittleLong(buf.cursize);
	if (buf.cursize == -1)
	{
		CL_DemoCompleted();
		return;
	}

	if (buf.cursize > buf.maxsize)
	{
		Com_FuncDrop("demoMsglen > MAX_MSGLEN");
	}

	r = FS_Read(buf.data, buf.cursize, clc.demo.file);
	if (r != buf.cursize)
	{
		Com_FuncPrinf("Demo file was truncated.\n");
		CL_DemoCompleted();
		return;
	}

	clc.lastPacketTime = cls.realtime;
	buf.readcount      = 0;
	CL_ParseServerMessage(&buf);
}

/**
 * @brief CL_CompleteDemoName
 * @param args - unused
 * @param[in] argNum
 */
static void CL_CompleteDemoName(char *args, int argNum)
{
	if (argNum == 2)
	{
		char demoExt[16];

		Com_sprintf(demoExt, sizeof(demoExt), ".%s%d", DEMOEXT, PROTOCOL_VERSION);
		Field_CompleteFilename("demos", demoExt, qtrue, qtrue);
	}
}

/**
 * @brief Usage: demo \<demoname\>
 */
void CL_PlayDemo_f(void)
{
	char name[MAX_OSPATH], retry[MAX_OSPATH];
	char *demoFile, *ext_test;
	int  protocol, i;

	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("playdemo <demoname>\n");
		return;
	}

	// make sure a local server is killed
	Cvar_Set("sv_killserver", "1");
	SV_Frame(0);

	CL_Disconnect(qtrue);

	Cvar_Set("cl_autorecord", "0");

	// open the demo file (should be the last arg)
	demoFile = Cmd_Argv(Cmd_Argc() - 1);
	// check for an extension .DEMOEXT_?? (?? is protocol)
	ext_test = strrchr(demoFile, '.');

	if (ext_test && !Q_stricmpn(ext_test + 1, DEMOEXT, ARRAY_LEN(DEMOEXT) - 1))
	{
		protocol = Q_atoi(ext_test + ARRAY_LEN(DEMOEXT));

		for (i = 0; demo_protocols[i]; i++)
		{
			if (demo_protocols[i] == protocol)
			{
				break;
			}
		}

		if (demo_protocols[i] || protocol == PROTOCOL_VERSION)
		{
			if (Sys_PathAbsolute(demoFile))
			{
				char *nameOnly = strrchr(demoFile, '/');
				FS_FOpenFileReadFullDir(demoFile, &clc.demo.file);

				if (nameOnly)
				{
					demoFile = nameOnly + 1;
				}
			}
			else
			{
				Com_sprintf(name, sizeof(name), "demos/%s", demoFile);
				FS_FOpenFileRead(name, &clc.demo.file, qtrue);
			}
		}
		else
		{
			size_t len;

			Com_FuncPrinf("Protocol %d not supported for demos\n", protocol);
			len = ext_test - demoFile;

			if (len >= ARRAY_LEN(retry))
			{
				len = ARRAY_LEN(retry) - 1;
			}

			Q_strncpyz(retry, demoFile, len + 1);
			retry[len] = '\0';
			protocol   = CL_WalkDemoExt(retry, name, &clc.demo.file);
		}
	}
	else
	{
		protocol = CL_WalkDemoExt(demoFile, name, &clc.demo.file);
	}

	if (!clc.demo.file)
	{
		Com_FuncDrop("couldn't open %s", name);
	}

	Con_Close();

#if NEW_DEMOFUNC
	CL_AllocateDemoPoints();
	CL_ParseDemo();
#endif

	Q_strncpyz(clc.demo.demoName, demoFile, sizeof(clc.demo.demoName));

	if (Cmd_Argc() == 3)
	{
		char *param = Cmd_Argv(1);

		if (!Q_stricmp(param, "pure"))
		{
			clc.demo.pure = qtrue;
		}
		else if (!Q_stricmp(param, "dirty"))
		{
			clc.demo.pure = qfalse;
		}
	}
	else
	{
		clc.demo.pure = Cvar_VariableIntegerValue("sv_pure") != 0;
	}

	cls.state        = CA_CONNECTED;
	clc.demo.playing = qtrue;

	if (Cvar_VariableValue("cl_wavefilerecord") != 0.f)
	{
		CL_WriteWaveOpen();
	}

	Q_strncpyz(cls.servername, demoFile, sizeof(cls.servername));

	// read demo messages until connected
	while (cls.state >= CA_CONNECTED && cls.state < CA_PRIMED)
	{
		CL_ReadDemoMessage();
	}
	// don't get the first snapshot this frame, to prevent the long
	// time from the gamestate load from messing causing a time skip
	clc.demo.firstFrameSkipped = qfalse;
}

/**
 * @brief Called when a demo or cinematic finishes
 * If the "nextdemo" cvar is set, that command will be issued
 */
void CL_NextDemo(void)
{
	char v[MAX_STRING_CHARS];

	Q_strncpyz(v, Cvar_VariableString("nextdemo"), sizeof(v));
	v[MAX_STRING_CHARS - 1] = 0;
	Com_FuncDPrinf("CL_NextDemo: %s\n", v);
	if (!v[0])
	{
		return;
	}

	Cvar_Set("nextdemo", "");
	Cbuf_AddText(v);
	Cbuf_AddText("\n");
	Cbuf_Execute();
}

#if NEW_DEMOFUNC
/**
 * @brief CL_Rewind_f
 */
void CL_Rewind_f(void)
{
	double t;

	if (!clc.demo.playing)
	{
		Com_FuncPrinf("not playing demo can't rewind\n");
		return;
	}

	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("usage:  rewind <time in seconds>\n");
		return;
	}

	if (!Q_isnumeric(Cmd_Argv(1)[0]))
	{
		t = (double)Cvar_VariableValue(Cmd_Argv(1)) * 1000.0;
	}
	else
	{
		t = Q_atof(Cmd_Argv(1)) * 1000.0;
	}

	if (cl.serverTime <= 0)
	{
		Com_FuncDrop("Servertime was unacceptable: %i\n", cl.serverTime);
	}

	DEMODEBUG("Servertime: %d snaptime: %d\n", cl.serverTime, cl.snap.serverTime);

	CL_RewindDemo((double)cl.serverTime + di.Overf - t);
}

/**
 * @brief CL_FastForward_f
 */
void CL_FastForward_f(void)
{
	double t;
	double wantedTime;

	if (!clc.demo.playing)
	{
		Com_FuncPrinf("not playing demo can't fast forward\n");
		return;
	}

	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("usage:  fastforward <time in seconds>\n");
		return;
	}

	if (!Q_isnumeric(Cmd_Argv(1)[0]))
	{
		t = (double)Cvar_VariableValue(Cmd_Argv(1)) * 1000.0;
	}
	else
	{
		t = Q_atof(Cmd_Argv(1)) * 1000.0;
	}

	if (cl.snap.serverTime)
	{
		wantedTime = (double)cl.serverTime + di.Overf + t;
	}
	else
	{
		wantedTime = (double)di.firstServerTime + t;
	}

	CL_DemoFastForward(wantedTime);
}

/**
 * @brief CL_SeekServerTime_f
 */
void CL_SeekServerTime_f(void)
{
	double f;

	if (!clc.demo.playing)
	{
		Com_FuncPrinf("not playing demo can't seek\n");
		return;
	}

	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("usage:  seekservertime <time in milliseconds>\n");
		return;
	}

	f = Q_atof(Cmd_Argv(1));
	DEMODEBUG("%f\n", f);

	CL_DemoSeekMs(f, -1);
}

/**
 * @brief CL_Seek_f
 */
void CL_Seek_f(void)
{
	double t;

	if (!clc.demo.playing)
	{
		Com_FuncPrinf("not playing demo can't seek\n");
		return;
	}

	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("usage:  seek <time in seconds>\n");
		return;
	}

	if (!Q_isnumeric(Cmd_Argv(1)[0]))
	{
		t = (double)Cvar_VariableValue(Cmd_Argv(1)) * 1000.0;
	}
	else
	{
		t = Q_atof(Cmd_Argv(1)) * 1000.0;
	}

	CL_DemoSeekMs((double)di.firstServerTime + t, -1);
}

/**
 * @brief CL_SeekEnd_f
 */
void CL_SeekEnd_f(void)
{
	double t;

	if (!clc.demo.playing)
	{
		Com_FuncPrinf("not playing demo can't seek\n");
		return;
	}

	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("usage:  seek <time in seconds>\n");
		return;
	}

	if (!Q_isnumeric(Cmd_Argv(1)[0]))
	{
		t = (double)Cvar_VariableValue(Cmd_Argv(1)) * 1000.0;
	}
	else
	{
		t = Q_atof(Cmd_Argv(1)) * 1000.0;
	}

	CL_DemoSeekMs((double)di.lastServerTime - t, -1);
}

/**
 * @brief CL_SeekNext_f
 */
void CL_SeekNext_f(void)
{
	snapshot_t snapshot;
	qboolean   r;
	int        i;

	if (cl.snap.serverTime == di.lastServerTime)
	{
		Com_FuncDPrinf("at last snap\n");
		return;
	}

	// takes into account offline demos with snaps with same server time
	if (cl.serverTime < cl.snap.serverTime)
	{
		CL_DemoSeekMs(0, cl.snap.serverTime);
		return;
	}

	i = 1;
	while (1)
	{
		r = CL_PeekSnapshot(cl.snap.messageNum + i, &snapshot);
		if (!r)
		{
			Com_FuncPrinf("couldn't get next snapshot\n");
			return;
		}

		if (snapshot.serverTime > cl.serverTime)
		{
			break;
		}
		i++;
	}

	CL_DemoSeekMs(0, snapshot.serverTime);
}

/**
 * @brief CL_SeekPrev_f
 */
void CL_SeekPrev_f(void)
{
	clSnapshot_t *clSnap;
	int          i = 0;

	if (cl.snap.serverTime == di.firstServerTime)
	{
		Com_FuncPrinf("at first snap\n");
		return;
	}

	// takes into account offline demos with snapshots having same server time
	while (qtrue)
	{
		clSnap = &cl.snapshots[(cl.snap.messageNum - i) & PACKET_MASK];
		if (clSnap->serverTime < cl.serverTime)
		{
			break;
		}
		i++;
	}

	CL_DemoSeekMs(0, clSnap->serverTime);
}
#endif

/**
 * @brief CL_PauseDemo_f
 */
void CL_PauseDemo_f(void)
{
	if (!clc.demo.playing)
	{
		return;
	}

	if (!CL_CgameDemoToolsSupported())
	{
		Com_FuncPrinf("Demo pausing is only supported on %s mod, sorry\n", DEFAULT_MODGAME);
		return;
	}

#if NEW_DEMOFUNC
	if (!cl_freezeDemo->integer)
	{
		demoPauseTime = cls.realtime;
	}
	else
	{
		cls.realtime = demoPauseTime;
	}
#endif

	Cvar_SetValue("cl_freezeDemo", !cl_freezeDemo->integer);
}


#if NEW_DEMOFUNC
/**
 * @enum demoClipState_t
 * @brief Steps of a clip recorded with the democlip command
 */
typedef enum
{
	DEMOCLIP_NONE = 0,
	DEMOCLIP_LOADING,                   ///< the demo command is running
	DEMOCLIP_SETTLE,                    ///< playback starting, not yet seeked
	DEMOCLIP_PREROLL,                   ///< seeked, playing in fixed steps up to the first frame
	DEMOCLIP_RECORD
} demoClipState_t;

#define DEMOCLIP_SETTLE_FRAMES  2       ///< frames cgame gets before the seek
#define DEMOCLIP_PREROLL_MSEC   1000    ///< a whole second, so fixed steps of any integer frame rate land on the start time
#define DEMOCLIP_WAIT_FOREVER   0x40000000
#define DEMOCLIP_DEFAULT_SV_FPS 20

static struct
{
	demoClipState_t state;
	char name[MAX_QPATH];
	qboolean avi;
	int fps;
	int startTime;                      ///< server time of the first frame
	int numFrames;
	int framesDone;
	int firstFrameTime;
} demoClip;

#define DEMOCLIPS_MAX_TEXT  65536       ///< queued commands of a list, well inside the command buffer
#define DEMOCLIPS_MAX_NAMES 512

/**
 * @struct demoClipList
 * @brief The list being run by the democlips command. Each clip starts with an exit
 * code of 0, so that a failure can be put down to that clip.
 */
static struct
{
	qboolean active;
	qboolean clipPending;               ///< the current clip's result isn't counted yet
	char file[MAX_QPATH];
	char clipName[MAX_QPATH];
	int total;
	int failed;
	int exitCode;                       ///< exit code from before the list
	char failedNames[DEMOCLIPS_MAX_NAMES];
	char shortNames[DEMOCLIPS_MAX_NAMES];
} demoClipList;

/**
 * @brief Adds a name to a list printed in the summary, which is cut off if it gets long
 * @param[in,out] names
 * @param[in] name
 */
static void CL_DemoClipListAddName(char *names, const char *name)
{
	if (strlen(names) + strlen(name) + 6 < DEMOCLIPS_MAX_NAMES)
	{
		Q_strcat(names, DEMOCLIPS_MAX_NAMES, " ");
		Q_strcat(names, DEMOCLIPS_MAX_NAMES, name);
	}
	else if (!strstr(names, "..."))
	{
		Q_strcat(names, DEMOCLIPS_MAX_NAMES, " ...");
	}
}

/**
 * @brief Counts the result of the clip that just ran in a list
 */
static void CL_DemoClipListCountClip(void)
{
	if (!demoClipList.active || !demoClipList.clipPending)
	{
		return;
	}

	demoClipList.clipPending = qfalse;

	if (Com_ExitCode())
	{
		demoClipList.failed++;
		CL_DemoClipListAddName(demoClipList.failedNames, demoClipList.clipName);
		Com_SetExitCode(0);
	}
}

/**
 * @brief Ends the clip, and lets the commands queued behind it run
 * @param[in] finished qfalse if the clip was cut short
 */
static void CL_DemoClipEnd(qboolean finished)
{
	demoClip.state = DEMOCLIP_NONE;
	Cbuf_SetWait(0);

	if (finished)
	{
		Com_Printf("democlip: %s: %d frames at %d fps, server time %d to %d\n",
		           demoClip.name, demoClip.framesDone, demoClip.fps, demoClip.firstFrameTime, cl.serverTime);
	}
	else
	{
		Com_Printf(S_COLOR_YELLOW "democlip: %s: stopped early, %d frames were wanted\n", demoClip.name, demoClip.numFrames);

		// a clip cut short by the end of the demo is what the demo has, so it isn't a failure
		if (!demoClipDemoEnded)
		{
			Com_SetExitCode(1);
		}
		else if (demoClipList.active)
		{
			CL_DemoClipListAddName(demoClipList.shortNames, demoClip.name);
		}
	}
}

/**
 * @brief CL_DemoClipActive
 * @return qtrue from loading the clip's demo until the clip has ended
 */
qboolean CL_DemoClipActive(void)
{
	return demoClip.state != DEMOCLIP_NONE ? qtrue : qfalse;
}

/**
 * @brief CL_DemoClipInPreroll
 * @return qtrue while playing up to the first frame of the clip
 */
qboolean CL_DemoClipInPreroll(void)
{
	return demoClip.state == DEMOCLIP_PREROLL ? qtrue : qfalse;
}

/**
 * @brief Runs the clip for this frame, before the frame's time is decided
 * @return frame rate when the frame must step like a video frame without being
 * captured by the normal video path, otherwise 0
 */
int CL_DemoClipBeginFrame(void)
{
	if (demoClip.state == DEMOCLIP_NONE)
	{
		return 0;
	}

	// the demo command failed, and it has printed why
	if (demoClip.state == DEMOCLIP_LOADING)
	{
		demoClip.state = DEMOCLIP_NONE;
		Com_SetExitCode(1);
		return 0;
	}

	// the demo ended, or was replaced or dropped
	if (!clc.demo.playing || cls.state < CA_PRIMED)
	{
		CL_DemoClipEnd(qfalse);
		return 0;
	}

	switch (demoClip.state)
	{
	case DEMOCLIP_SETTLE:
		if (cls.state != CA_ACTIVE || ++demoClip.framesDone < DEMOCLIP_SETTLE_FRAMES)
		{
			return 0;
		}
		demoClip.framesDone = 0;
		demoClip.state      = DEMOCLIP_PREROLL;
		CL_DemoSeekMs((double)MAX(demoClip.startTime - DEMOCLIP_PREROLL_MSEC, di.firstServerTime), -1);
		return demoClip.fps;
	case DEMOCLIP_PREROLL:
		return demoClip.fps;
	case DEMOCLIP_RECORD:
		if (demoClip.framesDone == 1)
		{
			demoClip.firstFrameTime = cl.serverTime;
		}
		if (demoClip.framesDone >= demoClip.numFrames)
		{
			Cmd_ExecuteString("stopvideo");
			CL_DemoClipEnd(qtrue);
			return 0;
		}
		// without an open video the normal path would no longer step the frames
		if (!CL_VideoRecording())
		{
			CL_DemoClipEnd(qfalse);
			return 0;
		}
		demoClip.framesDone++;
		return 0;
	default:
		return 0;
	}
}

/**
 * @brief Starts the video if this frame reaches the clip's start time
 * @param[in] msec length of this frame
 */
void CL_DemoClipStartIfDue(int msec)
{
	if (demoClip.state != DEMOCLIP_PREROLL
	    || cls.realtime + msec + cl.serverTimeDelta - cl_timeNudge->integer < demoClip.startTime)
	{
		return;
	}

	Cmd_ExecuteString(va("%s \"%s\" %d", demoClip.avi ? "video" : "video-pipe", demoClip.name, demoClip.fps));

	if (!CL_VideoRecording())
	{
		CL_DemoClipEnd(qfalse);
		return;
	}

	demoClip.state      = DEMOCLIP_RECORD;
	demoClip.framesDone = 1;
	demoClipDemoEnded   = qfalse;
}

/**
 * @brief Converts a clip time to milliseconds
 * @param[in] arg seconds, or ticks with a leading t
 * @return milliseconds, rounded
 */
static int CL_DemoClipTimeToMs(const char *arg)
{
	if (arg[0] == 't' || arg[0] == 'T')
	{
		int svFps = Q_atoi(Info_ValueForKey(cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO], "sv_fps"));

		if (svFps <= 0)
		{
			svFps = DEMOCLIP_DEFAULT_SV_FPS;
		}
		return (int)floor(Q_atof(arg + 1) * 1000.0 / svFps + 0.5);
	}

	return (int)floor(Q_atof(arg) * 1000.0 + 0.5);
}

/**
 * @brief Records a part of a demo to a video, then runs the commands queued after it
 *
 * The clip's start and length follow demo time, so they don't depend on how fast
 * the machine runs or on counting wait commands.
 */
static void CL_DemoClip_f(void)
{
	char      demoName[MAX_OSPATH], start[32], length[32], name[MAX_QPATH];
	int       fps, startMs, lengthMs;
	qboolean  avi;
	const int argc = Cmd_Argc();

	// the previous clip's demo command failed, and no frame has run since
	if (demoClip.state == DEMOCLIP_LOADING)
	{
		Com_SetExitCode(1);
	}

	CL_DemoClipListCountClip();

	if (demoClipList.active && argc >= 5)
	{
		demoClipList.clipPending = qtrue;
		Q_strncpyz(demoClipList.clipName, Cmd_Argv(4), sizeof(demoClipList.clipName));
	}

	if (argc < 5 || argc > 7)
	{
		Com_Printf("usage: democlip <demo> <start> <length> <name> [fps] [avi]\n"
		           "  start and length are in seconds, or in ticks with a leading t (t1200)\n"
		           "  fps defaults to cl_aviFrameRate, avi writes an .avi without ffmpeg\n");
		Com_SetExitCode(1);
		return;
	}

	Q_strncpyz(demoName, Cmd_Argv(1), sizeof(demoName));
	Q_strncpyz(start, Cmd_Argv(2), sizeof(start));
	Q_strncpyz(length, Cmd_Argv(3), sizeof(length));
	Q_strncpyz(name, Cmd_Argv(4), sizeof(name));

	fps = cl_aviFrameRate->integer;
	avi = qfalse;

	if (argc >= 6)
	{
		if (!Q_stricmp(Cmd_Argv(5), "avi"))
		{
			avi = qtrue;
		}
		else
		{
			fps = Q_atoi(Cmd_Argv(5));
		}
	}
	if (argc == 7)
	{
		avi = !Q_stricmp(Cmd_Argv(6), "avi") ? qtrue : qfalse;
	}

	if (fps < 1 || fps > 1000)
	{
		Com_Printf(S_COLOR_RED "democlip: fps must be 1 to 1000\n");
		Com_SetExitCode(1);
		return;
	}

	// a missing demo drops out of this function, and the next frame clears the state
	demoClip.state = DEMOCLIP_LOADING;
	Cmd_ExecuteString(va("demo \"%s\"", demoName));

	if (!clc.demo.playing)
	{
		demoClip.state = DEMOCLIP_NONE;
		Com_SetExitCode(1);
		return;
	}

	startMs  = CL_DemoClipTimeToMs(start);
	lengthMs = CL_DemoClipTimeToMs(length);

	if (startMs < 0 || lengthMs <= 0 || di.firstServerTime + startMs >= di.lastServerTime)
	{
		Com_Printf(S_COLOR_RED "democlip: the clip must start inside the demo (%.1f s long) and have a length\n",
		           (double)(di.lastServerTime - di.firstServerTime) / 1000.0);
		demoClip.state = DEMOCLIP_NONE;
		Com_SetExitCode(1);
		return;
	}

	Q_strncpyz(demoClip.name, name, sizeof(demoClip.name));
	demoClip.avi        = avi;
	demoClip.fps        = fps;
	demoClip.startTime  = di.firstServerTime + startMs;
	demoClip.numFrames  = MAX((int)floor((double)lengthMs * fps / 1000.0 + 0.5), 1);
	demoClip.framesDone = 0;
	demoClip.state      = DEMOCLIP_SETTLE;
	demoClipDemoEnded   = qfalse;

	Cvar_Set("timescale", "1");
	Cvar_Set("cl_aviFrameRate", va("%d", fps)); // the sound follows it in the preroll too

	// hold the commands queued after this one until the clip is done
	Cbuf_SetWait(DEMOCLIP_WAIT_FOREVER);
}

/**
 * @brief Prints the summary of a list, queued behind its last clip
 */
static void CL_DemoClipsDone_f(void)
{
	if (!demoClipList.active)
	{
		return;
	}

	if (demoClip.state == DEMOCLIP_LOADING)
	{
		demoClip.state = DEMOCLIP_NONE;
		Com_SetExitCode(1);
	}

	CL_DemoClipListCountClip();

	Com_Printf("democlips: %s: %d of %d clips recorded\n", demoClipList.file,
	           demoClipList.total - demoClipList.failed, demoClipList.total);

	if (demoClipList.failedNames[0])
	{
		Com_Printf(S_COLOR_RED "democlips: failed:%s\n", demoClipList.failedNames);
	}
	if (demoClipList.shortNames[0])
	{
		Com_Printf(S_COLOR_YELLOW "democlips: cut short by the end of the demo:%s\n", demoClipList.shortNames);
	}

	Com_SetExitCode(demoClipList.failed ? 1 : demoClipList.exitCode);
	demoClipList.active = qfalse;
}

/**
 * @brief Records the clips in a text file, then runs the commands queued after it
 *
 * Each line holds the arguments of democlip. Blank lines, and lines starting with
 * # or //, are skipped. The arguments are queued quoted, so a line can only ever
 * run democlip.
 */
static void CL_DemoClips_f(void)
{
	char       filename[MAX_QPATH], line[MAX_STRING_CHARS];
	char       *queue, *names;
	const char *p;
	int        i, len, lineNum = 0;
	union
	{
		char *c;
		void *v;
	} f;

	if (Cmd_Argc() != 2)
	{
		Com_Printf("usage: democlips <file>\n"
		           "  each line of the file holds: <demo> <start> <length> <name> [fps] [avi]\n");
		Com_SetExitCode(1);
		return;
	}

	if (demoClip.state == DEMOCLIP_LOADING)
	{
		demoClip.state = DEMOCLIP_NONE;
		Com_SetExitCode(1);
	}

	Q_strncpyz(filename, Cmd_Argv(1), sizeof(filename));

	len = FS_ReadFile(filename, &f.v);
	if (len < 0 || !f.c)
	{
		Com_Printf(S_COLOR_RED "democlips: couldn't read %s\n", filename);
		Com_SetExitCode(1);
		return;
	}

	Com_Memset(&demoClipList, 0, sizeof(demoClipList));
	Q_strncpyz(demoClipList.file, filename, sizeof(demoClipList.file));
	demoClipList.exitCode = Com_ExitCode();
	Com_SetExitCode(0);

	queue    = Z_Malloc(DEMOCLIPS_MAX_TEXT);
	queue[0] = '\0';
	// output names of the lines queued so far, as "\n<name>.<type>\t<line>"
	names    = Z_Malloc(DEMOCLIPS_MAX_TEXT);
	names[0] = '\0';

	for (p = f.c; *p; )
	{
		const char *end = p;
		size_t     lineLen;

		while (*end && *end != '\n')
		{
			end++;
		}

		lineLen = MIN((size_t)(end - p), sizeof(line) - 1);
		Com_Memcpy(line, p, lineLen);
		line[lineLen] = '\0';
		p             = *end ? end + 1 : end;
		lineNum++;

		if (line[0] == '#')
		{
			continue;
		}

		Cmd_TokenizeString(line);

		if (Cmd_Argc() == 0)
		{
			continue;
		}

		demoClipList.total++;

		if (Cmd_Argc() < 4 || Cmd_Argc() > 6)
		{
			Com_Printf(S_COLOR_RED "democlips: %s line %d: expected <demo> <start> <length> <name> [fps] [avi]\n", filename, lineNum);
			demoClipList.failed++;
			CL_DemoClipListAddName(demoClipList.failedNames, va("line%d", lineNum));
			continue;
		}

		// a later clip with the same output file would replace the earlier one
		{
			const int  argc = Cmd_Argc();
			const char *type;
			char       key[MAX_QPATH + 8];
			const char *used;

			type = ((argc >= 5 && !Q_stricmp(Cmd_Argv(4), "avi")) || (argc == 6 && !Q_stricmp(Cmd_Argv(5), "avi"))) ? "avi" : "pipe";
			Com_sprintf(key, sizeof(key), "\n%s.%s\t", Cmd_Argv(3), type);
			Q_strlwr(key);

			used = strstr(names, key);
			if (used)
			{
				Com_Printf(S_COLOR_RED "democlips: %s line %d: %s is already the name of the clip on line %d\n",
				           filename, lineNum, Cmd_Argv(3), Q_atoi(used + strlen(key)));
				demoClipList.failed++;
				CL_DemoClipListAddName(demoClipList.failedNames, va("line%d", lineNum));
				continue;
			}

			if (strlen(names) + strlen(key) + 16 < DEMOCLIPS_MAX_TEXT)
			{
				Q_strcat(names, DEMOCLIPS_MAX_TEXT, va("%s%d", key, lineNum));
			}
		}

		{
			char command[MAX_STRING_CHARS * 2];

			Q_strncpyz(command, "democlip", sizeof(command));
			for (i = 0; i < Cmd_Argc(); i++)
			{
				Q_strcat(command, sizeof(command), va(" \"%s\"", Cmd_Argv(i)));
			}
			Q_strcat(command, sizeof(command), "\n");

			if (strlen(queue) + strlen(command) + 32 >= DEMOCLIPS_MAX_TEXT)
			{
				Com_Printf(S_COLOR_RED "democlips: %s is too long, nothing was recorded\n", filename);
				Com_SetExitCode(1);
				demoClipList.active = qfalse;
				Z_Free(queue);
				Z_Free(names);
				FS_FreeFile(f.v);
				return;
			}

			Q_strcat(queue, DEMOCLIPS_MAX_TEXT, command);
		}
	}

	FS_FreeFile(f.v);
	Z_Free(names);

	if (demoClipList.total == 0)
	{
		Com_Printf(S_COLOR_RED "democlips: %s has no clips\n", filename);
		Com_SetExitCode(1);
		Z_Free(queue);
		return;
	}

	demoClipList.active = qtrue;
	Q_strcat(queue, DEMOCLIPS_MAX_TEXT, "democlipsdone");
	Cbuf_ExecuteText(EXEC_INSERT, queue);
	Z_Free(queue);
}
#else
qboolean CL_DemoClipActive(void)
{
	return qfalse;
}

qboolean CL_DemoClipInPreroll(void)
{
	return qfalse;
}

int CL_DemoClipBeginFrame(void)
{
	return 0;
}

void CL_DemoClipStartIfDue(int msec)
{
}
#endif

/**
 * @brief CL_PauseDemo_f
 * @brief Simple wrapper command for "timedemo 1; demo <demoname>"
 */
static void CL_StartBenchmark_f(void)
{
	if (Cmd_Argc() < 2)
	{
		Com_FuncPrinf("benchmark <demoname>\n");
		return;
	}

	// enable timedemo if it isn't set already (and keep track if we changed the value, so we can restore it)
	if (!Cvar_VariableIntegerValue("timedemo"))
	{
		Cvar_Set("timedemo", "1");
		cls.resetTimedemoCvar = qtrue;
	}

	cls.benchmarking = qtrue;
	Cbuf_ExecuteText(EXEC_APPEND, va("demo %s", Cmd_Argv(1)));
}

/**
 * @brief CL_DemoInit
 */
void CL_DemoInit(void)
{
	Cmd_AddCommand("record", CL_Record_f);
	Cmd_AddCommand("stoprecord", CL_StopRecord_f);
	Cmd_AddCommand("demo", CL_PlayDemo_f);
	Cmd_SetCommandCompletionFunc("demo", CL_CompleteDemoName);
	Cmd_AddCommand("pausedemo", CL_PauseDemo_f);

#if NEW_DEMOFUNC
	Cmd_AddCommand("rewind", CL_Rewind_f);
	Cmd_AddCommand("fastforward", CL_FastForward_f);
	Cmd_AddCommand("seekservertime", CL_SeekServerTime_f);
	Cmd_AddCommand("seek", CL_Seek_f);
	Cmd_AddCommand("seekend", CL_SeekEnd_f);
	Cmd_AddCommand("seeknext", CL_SeekNext_f);
	Cmd_AddCommand("seekprev", CL_SeekPrev_f);
	Cmd_AddCommand("democlip", CL_DemoClip_f, "Records a part of a demo to a video.", CL_CompleteDemoName);
	Cmd_AddCommand("democlips", CL_DemoClips_f, "Records the clips listed in a text file.");
	Cmd_AddCommand("democlipsdone", CL_DemoClipsDone_f, "Ends a democlips list, queued by democlips.");

	cl_maxRewindBackups = Cvar_Get("cl_maxRewindBackups", va("%i", MAX_REWIND_BACKUPS), CVAR_ARCHIVE_ND | CVAR_LATCH);
#endif

	Cmd_AddCommand("benchmark", CL_StartBenchmark_f, "Start a timedemo benchmark on given demo file.", CL_CompleteDemoName);
}

/**
 * @brief CL_DemoShutdown
 */
void CL_DemoShutdown(void)
{
	Cmd_RemoveCommand("record");
	Cmd_RemoveCommand("stoprecord");
	Cmd_RemoveCommand("demo");
	Cmd_RemoveCommand("pausedemo");

#if NEW_DEMOFUNC
	Cmd_RemoveCommand("rewind");
	Cmd_RemoveCommand("fastforward");
	Cmd_RemoveCommand("seekservertime");
	Cmd_RemoveCommand("seek");
	Cmd_RemoveCommand("seekend");
	Cmd_RemoveCommand("seeknext");
	Cmd_RemoveCommand("seekprev");
	Cmd_RemoveCommand("democlip");
	Cmd_RemoveCommand("democlips");
	Cmd_RemoveCommand("democlipsdone");
#endif
}
