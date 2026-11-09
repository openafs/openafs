/*
 * Copyright (c) 2007, Hartmut Reuter,
 * RZG, Max-Planck-Institut f. Plasmaphysik.
 * All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *   1. Redistributions of source code must retain the above copyright
 *      notice, this list of conditions and the following disclaimer.
 *   2. Redistributions in binary form must reproduce the above copyright
 *      notice, this list of conditions and the following disclaimer in
 *      the documentation and/or other materials provided with the
 *      distribution.
 *
 * THIS SOFTWARE IS PROVIDED ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES,
 * INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY
 * AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Revised in 2010 by Chaz Chandler to enhance clientless operations.
 * Now utilizes libafscp by Chaskiel Grundman.
 * Work funded in part by Sine Nomine Associates (http://www.sinenomine.net/)
 */

#include <afsconfig.h>
#include <afs/param.h>
#include <afs/stds.h>

#include <roken.h>

#ifdef AFS_NT40_ENV
#include <windows.h>
#define _CRT_RAND_S
#include <afs/smb_iocons.h>
#include <afs/afsd.h>
#include <afs/cm_ioctl.h>
#include <afs/pioctl_nt.h>
#include <WINNT/syscfg.h>
#else
#include <afs/afsint.h>
#define FSINT_COMMON_XG 1
#include <afs/unified_afs.h>
#endif

#include <afs/opr.h>
#include <afs/cmd.h>
#include <afs/auth.h>
#include <afs/vlserver.h>
#include <afs/ihandle.h>
#include <afs/com_err.h>
#include <afs/afscp.h>

#ifdef HAVE_DIRECT_H
#include <direct.h>
#endif
#include <hcrypto/md5.h>
#ifdef AFS_PTHREAD_ENV
pthread_key_t uclient_key;
#endif

/* A file given on the command line, either by AFS path or by FID. */
enum filespec_type {
    FILESPEC_PATH = 1,
    FILESPEC_FID,
};

struct filespec {
    enum filespec_type type;
    union {
	char *path;		/* FILESPEC_PATH */
	struct AFSFid fid;	/* FILESPEC_FID */
    } u;
};

struct filespec_buf {
    char buffer[64];		/* Format buffer for FILESPEC_FID */
};

struct synthesize {
    int enabled;		/* Set if -synthesize option given */
    afs_int64 length;		/* Number of bytes to generate */
};

static int lockFile(struct filespec *spec, int locktype, int waittime);
static int readFile(struct filespec *spec, int readDir, int md5sum);
static int writeFile(struct filespec *spec, int append, int force, int md5sum,
		     struct synthesize synth);
static void printDatarate(void);
static void summarizeDatarate(struct timeval *, const char *);
static afs_int32 GetVenusFidByFid(struct AFSFid *, int,
				  struct afscp_venusfid **);
static afs_int32 GetVenusFidByPath(char *, struct afscp_venusfid **);
static int BreakUpPath(char *, char **, char **);
#ifdef AFS_NT40_ENV
static void ConvertAFSPath(char **);
#endif

static char pnp[AFSPATHMAX];	/* filename of this program when called */
static int verbose = 0;		/* Set if -verbose option given */

static struct timeval starttime, opentime, readtime, writetime;
static afs_uint64 xfered = 0;
static struct timeval now;
#ifdef AFS_NT40_ENV
static int Timezone;            /* Roken gettimeofday ignores the timezone */
#else
static struct timezone Timezone;
#endif

#define BUFFLEN 65536
#define WRITEBUFLEN (BUFFLEN * 1024)
#define MEGABYTE_F 1048576.0f

static MD5_CTX md5;

struct wbuf {
    struct wbuf *next;
    afs_uint32 offset;		/* offset inside the buffer */
    afs_uint32 buflen;		/* total length == BUFFLEN */
    afs_uint32 used;		/* bytes used inside buffer */
    char buf[BUFFLEN];
};

enum optionsList {
    OPT_file,
    OPT_fid,
    OPT_dir,
    OPT_cell,
    OPT_verbose,
    OPT_clear,
    OPT_crypt,
    OPT_md5,
    OPT_force,
    OPT_synthesize,
    OPT_realm,
    OPT_waitseconds,
    OPT_readlock,
    OPT_as_user,
};

/*!
 * Free the resources held by a filespec.
 *
 * \param[in]	spec	filespec to free
 */
static void
FreeFileSpec(struct filespec *spec)
{
    if (spec->type == FILESPEC_PATH) {
	free(spec->u.path);
	spec->u.path = NULL;
    }
}

/*!
 * Format a filespec as a string for messages.
 *
 * \param[in]	spec	filespec to format
 * \param[in]	buf	buffer to hold a formatted FID
 *
 * \return the AFS path, or the FID formatted in buf
 *
 * \note The returned string is valid only while both spec and buf are.
 */
static const char *
FormatFileSpec(struct filespec *spec, struct filespec_buf *buf)
{
    if (spec->type == FILESPEC_FID) {
	snprintf(buf->buffer, sizeof(buf->buffer), "%lu.%lu.%lu",
		 afs_printable_uint32_lu(spec->u.fid.Volume),
		 afs_printable_uint32_lu(spec->u.fid.Vnode),
		 afs_printable_uint32_lu(spec->u.fid.Unique));
	return buf->buffer;
    }
    return spec->u.path;
}

/*!
 * Get a 64-bit integer option value.
 *
 * \param[in]	as	parsed command syntax
 * \param[in]	pos	option offset
 * \param[out]	value	option value
 *
 * \return 0 on success
 * \retval CMD_MISSING	the option was not given
 * \retval EINVAL	the option value is not a valid integer
 */
static int
OptionAsInt64(struct cmd_syndesc *as, int pos, afs_int64 *value)
{
    char *str = NULL;
    int code;

    code = cmd_OptionAsString(as, pos, &str);
    if (code != 0) {
	return code;
    }

    if (util_GetInt64(str, value) != 0) {
	fprintf(stderr, "%s: invalid value '%s' for %s\n", pnp, str,
		as->parms[pos].name);
	code = EINVAL;
    }

    free(str);
    return code;
}

/*!
 * Get the -synthesize option value.
 *
 * \param[in]	as	parsed command syntax
 * \param[in]	pos	option offset
 * \param[out]	synth	synthesize settings; synth->enabled is left
 *			unset when the option was not given
 *
 * \return 0 on success
 * \retval EINVAL	the option value is not a valid length
 */
static int
OptionAsSynthesize(struct cmd_syndesc *as, int pos, struct synthesize *synth)
{
    int code;

    memset(synth, 0, sizeof(*synth));

    if (cmd_OptionPresent(as, pos)) {
	code = OptionAsInt64(as, pos, &synth->length);
	if (code != 0) {
	    return code;
	}
	synth->enabled = 1;
    }

    return 0;
}

/*!
 * Get a path option value as a filespec.
 *
 * \param[in]	as	parsed command syntax
 * \param[in]	pos	option offset
 * \param[out]	spec	filespec for the AFS path
 *
 * \return 0 on success
 * \retval CMD_MISSING	the option was not given
 *
 * \note Free the filespec with FreeFileSpec(), even on failure.
 */
static int
OptionAsPath(struct cmd_syndesc *as, int pos, struct filespec *spec)
{
    int code;

    memset(spec, 0, sizeof(*spec));
    spec->type = FILESPEC_PATH;

    code = cmd_OptionAsString(as, pos, &spec->u.path);
    if (code != 0) {
	return code;
    }

#ifdef AFS_NT40_ENV
    ConvertAFSPath(&spec->u.path);
#endif /* AFS_NT40_ENV */
    return 0;
}

/*!
 * Get a FID option value as a filespec.
 *
 * The FID is given as three numbers separated by dots, representing (in
 * order) the volume id, vnode number, and uniquifier, e.g. "576821346.1.1".
 *
 * \param[in]	as	parsed command syntax
 * \param[in]	pos	option offset
 * \param[out]	spec	filespec for the FID
 *
 * \return 0 on success
 * \retval CMD_MISSING	the option was not given
 * \retval EINVAL	the option value is not a valid FID
 *
 * \note Free the filespec with FreeFileSpec(), even on failure.
 */
static int
OptionAsFid(struct cmd_syndesc *as, int pos, struct filespec *spec)
{
    char *str = NULL;
    int code;
    unsigned long f1, f2, f3;

    memset(spec, 0, sizeof(*spec));
    spec->type = FILESPEC_FID;

    code = cmd_OptionAsString(as, pos, &str);
    if (code != 0) {
	return code;
    }

    if (sscanf(str, "%lu.%lu.%lu", &f1, &f2, &f3) != 3) {
	code = EINVAL;
	afs_com_err(pnp, code, "(invalid FID triple: %s)", str);
	goto done;
    }
    spec->u.fid.Volume = (afs_uint32) f1;
    spec->u.fid.Vnode = (afs_uint32) f2;
    spec->u.fid.Unique = (afs_uint32) f3;

 done:
    free(str);
    return code;
}

/*!
 *  returns difference in seconds between two times
 *
 *  \param[in]	from	start time
 *  \param[in]	to	end time
 *
 *  \post returns "to" minus "from" in seconds
 *
 */
static_inline float
time_elapsed(struct timeval *from, struct timeval *to)
{
    return (float)(to->tv_sec + (to->tv_usec * 0.000001) - from->tv_sec -
		   (from->tv_usec * 0.000001));
} /* time_elapsed */

/*!
 * prints current average data transfer rate at no less than 30-second intervals
 */
static void
printDatarate(void)
{
    static float oldseconds = 0.0;
    static afs_uint64 oldxfered = 0;
    float seconds;

    gettimeofday(&now, &Timezone);
    seconds = time_elapsed(&opentime, &now);
    if ((seconds - oldseconds) > 30) {
	fprintf(stderr, "%llu MB transferred, present data rate = %.3f MB/sec.\n", xfered >> 20,	/* total bytes transferred, in MB */
		(xfered - oldxfered) / (seconds - oldseconds) / MEGABYTE_F);
	oldxfered = xfered;
	oldseconds = seconds;
    }
} /* printDatarate */

/*!
 * prints overall average data transfer rate and elapsed time
 *
 * \param[in]	tvp		current time (to compare with file open time)
 * \param[in]	xfer_type	string identify transfer type ("read" or "write")
 */
static void
summarizeDatarate(struct timeval *tvp, const char *xfer_type)
{
    float seconds = time_elapsed(&opentime, tvp);

    fprintf(stderr, "Transfer of %llu bytes took %.3f sec.\n",
	    xfered, seconds);
    fprintf(stderr, "Total data rate = %.03f MB/sec. for %s\n",
	    xfered / seconds / MEGABYTE_F, xfer_type);
} /* summarizeDatarate */

/*!
 * prints final MD5 sum of all file data transferred
 *
 * \param[in]	spec	file path or FID
 */
static void
summarizeMD5(struct filespec *spec)
{
    afs_uint32 md5int[4];
    const char *p;
    struct filespec_buf fsbuf;
    const char *fname = FormatFileSpec(spec, &fsbuf);

    MD5_Final((char *) &md5int[0], &md5);
    p = fname + strlen(fname);
    while (p > fname) {
	if (*(--p) == '/') {
	    ++p;
	    break;
	}
    }
    fprintf(stderr, "%08x%08x%08x%08x  %s\n", htonl(md5int[0]),
	    htonl(md5int[1]), htonl(md5int[2]), htonl(md5int[3]), p);
} /* summarizeMD5 */

#ifdef AFS_NT40_ENV
static void
ConvertAFSPath(char **fnp)
{
    char *p;

    for (p = *fnp; *p; p++) {
        if (*p == '\\')
           *p = '/';
    }

    p = *fnp;
    if (p[0] == '/' && p[1] == '/')
        *fnp = p+1;
}
#endif /* AFS_NT40_ENV */

/*!
 * Add the options common to all commands to a command syntax. These options
 * are processed by Initialize().
 *
 * \param[in]	as	command syntax
 */
static void
common_parms(struct cmd_syndesc *as)
{
    cmd_AddParmAtOffset(as, OPT_cell, "-cell", CMD_SINGLE, CMD_OPTIONAL,
			"cellname");
    cmd_AddParmAtOffset(as, OPT_verbose, "-verbose", CMD_FLAG, CMD_OPTIONAL,
			"show transfer times and data rates");
    cmd_AddParmAtOffset(as, OPT_clear, "-clear", CMD_FLAG, CMD_OPTIONAL,
			"do not encrypt network traffic");
    cmd_AddParmAtOffset(as, OPT_crypt, "-crypt", CMD_FLAG, CMD_OPTIONAL,
			"encrypt network traffic (default)");
    cmd_AddParmAtOffset(as, OPT_realm, "-realm", CMD_SINGLE, CMD_OPTIONAL,
			"REALMNAME");
    cmd_AddParmAtOffset(as, OPT_as_user, "-as-user", CMD_SINGLE, CMD_OPTIONAL,
			"username");
}

/*!
 * Process the options common to all commands. Called by libcmd before
 * the command handler.
 *
 * \param[in]	as	parsed command syntax
 * \param[in]	arock	unused
 *
 * \return 0 on success, -1 if the -cell or -as-user value cannot be set
 */
static int
Initialize(struct cmd_syndesc *as, void *arock)
{
    int code;
    char *cell = NULL;	/* Set if -cell option given */
    char *realm = NULL;	/* Set if -realm option given */
    char *user = NULL;	/* Set if -as-user option given */

    cmd_OptionAsFlag(as, OPT_verbose, &verbose);

    afscp_AnonymousAuth(1);

    /* -crypt is the default and overrides -clear */
    if (cmd_OptionPresent(as, OPT_clear) && !cmd_OptionPresent(as, OPT_crypt)) {
	afscp_Insecure();
    }

    /* Set the -as-user name. This must be done before the cell is looked up. */
    cmd_OptionAsString(as, OPT_as_user, &user);
    if (user != NULL) {
	code = afscp_LocalAuthAs(user);
	if (code != 0) {
	    afs_com_err(pnp, code, "error setting -as-user '%s'", user);
	    code = -1;
	    goto done;
	}
    }

    /* Set the realm name. This must be done before the cell is looked up. */
    cmd_OptionAsString(as, OPT_realm, &realm);
    if (realm != NULL) {
	afscp_SetDefaultRealm(realm);
    }

    cmd_OptionAsString(as, OPT_cell, &cell);
    if (cell != NULL) {
	code = afscp_SetDefaultCell(cell);
	if (code != 0) {
	    afs_com_err(pnp, afscp_errno, "error setting -cell '%s'", cell);
	    code = -1;
	    goto done;
	}
    }

    code = 0;

 done:
    free(cell);
    free(realm);
    free(user);
    return code;
}

static int
LockCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int locktype;
    int waittime = 0;

    code = OptionAsPath(as, OPT_file, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsInt(as, OPT_waitseconds, &waittime);

    if (cmd_OptionPresent(as, OPT_readlock)) {
	locktype = LockRead;
    } else {
	locktype = LockWrite;
    }

    code = lockFile(&spec, locktype, waittime);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
FidLockCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int locktype;
    int waittime = 0;

    code = OptionAsFid(as, OPT_fid, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsInt(as, OPT_waitseconds, &waittime);

    if (cmd_OptionPresent(as, OPT_readlock)) {
	locktype = LockRead;
    } else {
	locktype = LockWrite;
    }

    code = lockFile(&spec, locktype, waittime);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
UnlockCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int waittime = 0;

    code = OptionAsPath(as, OPT_file, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsInt(as, OPT_waitseconds, &waittime);

    code = lockFile(&spec, LockRelease, waittime);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
FidUnlockCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int waittime = 0;

    code = OptionAsFid(as, OPT_fid, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsInt(as, OPT_waitseconds, &waittime);

    code = lockFile(&spec, LockRelease, waittime);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
ReadCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int md5sum = 0;

    code = OptionAsPath(as, OPT_file, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsFlag(as, OPT_md5, &md5sum);

    code = readFile(&spec, 0, md5sum);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
FidReadCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int md5sum = 0;

    code = OptionAsFid(as, OPT_fid, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsFlag(as, OPT_md5, &md5sum);

    code = readFile(&spec, 0, md5sum);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
ReadDirCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int md5sum = 0;

    code = OptionAsPath(as, OPT_dir, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsFlag(as, OPT_md5, &md5sum);

    code = readFile(&spec, 1, md5sum);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
FidReadDirCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int md5sum = 0;

    code = OptionAsFid(as, OPT_fid, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsFlag(as, OPT_md5, &md5sum);

    code = readFile(&spec, 1, md5sum);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
WriteCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int md5sum = 0;
    int force = 0;
    struct synthesize synth;

    code = OptionAsPath(as, OPT_file, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsFlag(as, OPT_md5, &md5sum);
    cmd_OptionAsFlag(as, OPT_force, &force);
    code = OptionAsSynthesize(as, OPT_synthesize, &synth);
    if (code != 0) {
	goto done;
    }

    code = writeFile(&spec, 0, force, md5sum, synth);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
FidWriteCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    int md5sum = 0;
    int force = 0;
    struct synthesize synth;

    code = OptionAsFid(as, OPT_fid, &spec);
    if (code != 0) {
	goto done;
    }

    cmd_OptionAsFlag(as, OPT_md5, &md5sum);
    cmd_OptionAsFlag(as, OPT_force, &force);
    code = OptionAsSynthesize(as, OPT_synthesize, &synth);
    if (code != 0) {
	goto done;
    }

    code = writeFile(&spec, 0, force, md5sum, synth);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
AppendCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    struct synthesize synth;

    code = OptionAsPath(as, OPT_file, &spec);
    if (code != 0) {
	goto done;
    }

    code = OptionAsSynthesize(as, OPT_synthesize, &synth);
    if (code != 0) {
	goto done;
    }

    code = writeFile(&spec, 1, 0, 0, synth);

 done:
    FreeFileSpec(&spec);
    return code;
}

static int
FidAppendCmd(struct cmd_syndesc *as, void *arock)
{
    int code;
    struct filespec spec;
    struct synthesize synth;

    code = OptionAsFid(as, OPT_fid, &spec);
    if (code != 0) {
	goto done;
    }

    code = OptionAsSynthesize(as, OPT_synthesize, &synth);
    if (code != 0) {
	goto done;
    }

    code = writeFile(&spec, 1, 0, 0, synth);

 done:
    FreeFileSpec(&spec);
    return code;
}

int
main(int argc, char **argv)
{
    struct cmd_syndesc *ts;
    char *baseName;
    int code;

    /* try to get only the base name of this executable for use in logs */
#ifdef AFS_NT40_ENV
    char *p = strdup(argv[0]);
    ConvertAFSPath(&p);
    code = BreakUpPath(p, NULL, &baseName);
    free(p);
#else
    code = BreakUpPath(argv[0], NULL, &baseName);
#endif
    if (code > 0)
	strlcpy(pnp, baseName, AFSNAMEMAX);
    else
	strlcpy(pnp, argv[0], AFSPATHMAX);
    free(baseName);

#ifndef AFS_NT40_ENV
    initialize_uae_error_table();
#endif

#ifdef AFS_PTHREAD_ENV
    opr_Verify(pthread_key_create(&uclient_key, NULL) == 0);
#endif

    cmd_SetBeforeProc(Initialize, NULL);

    ts = cmd_CreateSyntax("lock", LockCmd, NULL, 0, "lock a file in AFS");
    cmd_AddParmAtOffset(ts, OPT_file, "-file", CMD_SINGLE, CMD_REQUIRED,
			"AFS-filename");
    cmd_AddParmAtOffset(ts, OPT_waitseconds, "-waitseconds", CMD_SINGLE,
			CMD_OPTIONAL, "seconds to wait before giving up");
    cmd_AddParmAtOffset(ts, OPT_readlock, "-readlock", CMD_FLAG, CMD_OPTIONAL,
			"read lock only");
    common_parms(ts);

    ts = cmd_CreateSyntax("fidlock", FidLockCmd, NULL, 0,
			  "lock by FID a file from AFS");
    cmd_AddParmAtOffset(ts, OPT_fid, "-fid", CMD_SINGLE, CMD_REQUIRED,
			"volume.vnode.uniquifier");
    cmd_AddParmAlias(ts, OPT_fid, "-vnode");
    cmd_AddParmAtOffset(ts, OPT_waitseconds, "-waitseconds", CMD_SINGLE,
			CMD_OPTIONAL, "seconds to wait before giving up");
    cmd_AddParmAtOffset(ts, OPT_readlock, "-readlock", CMD_FLAG, CMD_OPTIONAL,
			"read lock only");
    common_parms(ts);

    ts = cmd_CreateSyntax("unlock", UnlockCmd, NULL, 0, "unlock a file in AFS");
    cmd_AddParmAtOffset(ts, OPT_file, "-file", CMD_SINGLE, CMD_REQUIRED,
			"AFS-filename");
    cmd_AddParmAtOffset(ts, OPT_waitseconds, "-waitseconds", CMD_SINGLE,
			CMD_OPTIONAL, "seconds to wait before giving up");
    common_parms(ts);

    ts = cmd_CreateSyntax("fidunlock", FidUnlockCmd, NULL, 0,
			  "unlock by FID a file from AFS");
    cmd_AddParmAtOffset(ts, OPT_fid, "-fid", CMD_SINGLE, CMD_REQUIRED,
			"volume.vnode.uniquifier");
    cmd_AddParmAlias(ts, OPT_fid, "-vnode");
    cmd_AddParmAtOffset(ts, OPT_waitseconds, "-waitseconds", CMD_SINGLE,
			CMD_OPTIONAL, "seconds to wait before giving up");
    common_parms(ts);

    ts = cmd_CreateSyntax("read", ReadCmd, NULL, 0, "read a file from AFS");
    cmd_AddParmAtOffset(ts, OPT_file, "-file", CMD_SINGLE, CMD_REQUIRED,
			"AFS-filename");
    cmd_AddParmAtOffset(ts, OPT_md5, "-md5", CMD_FLAG, CMD_OPTIONAL,
			"calculate md5 checksum");
    common_parms(ts);

    ts = cmd_CreateSyntax("fidread", FidReadCmd, NULL, 0,
			  "read on a non AFS-client a file from AFS");
    cmd_AddParmAtOffset(ts, OPT_fid, "-fid", CMD_SINGLE, CMD_REQUIRED,
			"volume.vnode.uniquifier");
    cmd_AddParmAlias(ts, OPT_fid, "-vnode");
    cmd_AddParmAtOffset(ts, OPT_md5, "-md5", CMD_FLAG, CMD_OPTIONAL,
			"calculate md5 checksum");
    common_parms(ts);

    ts = cmd_CreateSyntax("readdir", ReadDirCmd, NULL, 0,
			  "read a directory from AFS");
    cmd_AddParmAtOffset(ts, OPT_dir, "-dir", CMD_SINGLE, CMD_REQUIRED,
			"AFS-dirname");
    cmd_AddParmAtOffset(ts, OPT_md5, "-md5", CMD_FLAG, CMD_OPTIONAL,
			"calculate md5 checksum");
    common_parms(ts);

    ts = cmd_CreateSyntax("fidreaddir", FidReadDirCmd, NULL, 0,
			  "read on a non AFS-client a directory from AFS");
    cmd_AddParmAtOffset(ts, OPT_fid, "-fid", CMD_SINGLE, CMD_REQUIRED,
			"volume.vnode.uniquifier");
    cmd_AddParmAlias(ts, OPT_fid, "-vnode");
    cmd_AddParmAtOffset(ts, OPT_md5, "-md5", CMD_FLAG, CMD_OPTIONAL,
			"calculate md5 checksum");
    common_parms(ts);

    ts = cmd_CreateSyntax("write", WriteCmd, NULL, 0,
			  "write a file into AFS");
    cmd_AddParmAtOffset(ts, OPT_file, "-file", CMD_SINGLE, CMD_REQUIRED,
			"AFS-filename");
    cmd_AddParmAtOffset(ts, OPT_md5, "-md5", CMD_FLAG, CMD_OPTIONAL,
			"calculate md5 checksum");
    cmd_AddParmAtOffset(ts, OPT_force, "-force", CMD_FLAG, CMD_OPTIONAL,
			"overwrite existing file");
    cmd_AddParmAtOffset(ts, OPT_synthesize, "-synthesize", CMD_SINGLE,
			CMD_OPTIONAL, "length");
    common_parms(ts);

    ts = cmd_CreateSyntax("fidwrite", FidWriteCmd, NULL, 0,
			  "write a file into AFS");
    cmd_AddParmAtOffset(ts, OPT_fid, "-fid", CMD_SINGLE, CMD_REQUIRED,
			"volume.vnode.uniquifier");
    cmd_AddParmAlias(ts, OPT_fid, "-vnode");
    cmd_AddParmAtOffset(ts, OPT_md5, "-md5", CMD_FLAG, CMD_OPTIONAL,
			"calculate md5 checksum");
    cmd_AddParmAtOffset(ts, OPT_force, "-force", CMD_FLAG, CMD_OPTIONAL,
			"overwrite existing file");
    cmd_AddParmAtOffset(ts, OPT_synthesize, "-synthesize", CMD_SINGLE,
			CMD_OPTIONAL, "length");
    common_parms(ts);

    ts = cmd_CreateSyntax("append", AppendCmd, NULL, 0,
			  "append to a file in AFS");
    cmd_AddParmAtOffset(ts, OPT_file, "-file", CMD_SINGLE, CMD_REQUIRED,
			"AFS-filename");
    cmd_AddParmAtOffset(ts, OPT_synthesize, "-synthesize", CMD_SINGLE,
			CMD_OPTIONAL, "length");
    common_parms(ts);

    ts = cmd_CreateSyntax("fidappend", FidAppendCmd, NULL, 0,
			  "append to a file in AFS");
    cmd_AddParmAtOffset(ts, OPT_fid, "-fid", CMD_SINGLE, CMD_REQUIRED,
			"volume.vnode.uniquifier");
    cmd_AddParmAlias(ts, OPT_fid, "-vnode");
    cmd_AddParmAtOffset(ts, OPT_synthesize, "-synthesize", CMD_SINGLE,
			CMD_OPTIONAL, "length");
    common_parms(ts);

    if (afscp_Init(NULL) != 0)
	exit(1);

    cmd_Dispatch(argc, argv);

    afscp_Finalize();
    exit(0);
} /* main */

/*!
 * look up cell info and verify FID info from user input
 *
 * \param[in]	fid		FID to look up in the default cell
 * \param[in]	onlyRW		bool: 1 = RW vol only, 0 = any vol type
 * \param[out]	avfpp		pointer to venusfid info
 *
 * \post *avfpp will contain the VenusFid info found for the FID
 *       given by fid and zero is
 *       returned.  If not found, an appropriate afs error code
 *       is returned and *avfpp will be NULL.
 *
 * \note Any non-NULL avfpp returned should later be freed with
 *       afscp_FreeFid() when no longer needed.
 */
static afs_int32
GetVenusFidByFid(struct AFSFid *fid, int onlyRW,
                 struct afscp_venusfid **avfpp)
{
    afs_int32 code = 0;
    struct stat sbuf;
    struct afscp_volume *avolp;

    if (*avfpp == NULL) {
	*avfpp = calloc(1, sizeof(struct afscp_venusfid));
	if ( *avfpp == NULL ) {
	    code = ENOMEM;
	    return code;
	}
    }

    (*avfpp)->cell = afscp_DefaultCell();
    if ((*avfpp)->cell == NULL) {
	if (afscp_errno == 0)
	    code = EINVAL;
	else
	    code = afscp_errno;
	return code;
    }

    (*avfpp)->fid = *fid;

    avolp = afscp_VolumeById((*avfpp)->cell, (*avfpp)->fid.Volume);
    if (avolp == NULL) {
	if (afscp_errno == 0)
	    code = ENOENT;
	else
	    code = afscp_errno;
	afs_com_err(pnp, code, "(finding volume %lu)",
		    afs_printable_uint32_lu((*avfpp)->fid.Volume));
	return code;
    }

    if ( onlyRW && (avolp->voltype != RWVOL) ) {
	avolp = afscp_VolumeByName((*avfpp)->cell, avolp->name, RWVOL);
	if (avolp == NULL) {
	    if (afscp_errno == 0)
		code = ENOENT;
	    else
		code = afscp_errno;
	    afs_com_err(pnp, code, "(finding volume %lu)",
		        afs_printable_uint32_lu((*avfpp)->fid.Volume));
	    return code;
	}
	(*avfpp)->fid.Volume = avolp->id; /* is this safe? */
    }

    code = afscp_Stat((*avfpp), &sbuf);
    if (code != 0) {
	afs_com_err(pnp, afscp_errno, "(stat failed with errno %d)", afscp_errno);
	return code;
    }
    return 0;
} /* GetVenusFidByFid */

/*!
 * Split a full path up into dirName and baseName components
 *
 * \param[in]	fullPath	can be absolute, relative, or local
 * \param[out]	dirName		pointer to output string or NULL
 * \param[out]	baseName	pointer to output string or NULL
 *
 * \post A buffer of appropriate size will be allocated into the output
 *       parameter baseName and the rightmost full path component of the
 *       fullPath copied into it; likewise, the other components of the
 *       fullPath (minus the trailing path separator) will be placed into
 *       the dirName output, which is also allocated to be the appropriate
 *       size.  If either dirName or baseName are NULL, only the non-NULL
 *       pointer will be allocated and filled in (but both can't be null
 *       or it would be pointless) -- so the caller can retrieve, say,
 *       only baseName if desired.  The return code is the number of
 *       strings allocated and copied:
 *       0 if neither dirName nor baseName could be filled in
 *       1 if either dirName or baseName were filled in
 *       2 if both dirName and baseName were filled in
 */
static int
BreakUpPath(char *fullPath, char **dirName, char **baseName)
{
    char *lastSlash;
    size_t dirNameLen = 0;
    int code = 0, useDirName = 1, useBaseName = 1;

    if (fullPath == NULL) {
	return code;
    }

    /* Track what we need to output and initialize output variables to NULL. */
    if (dirName == NULL)
	useDirName = 0;
    else
	*dirName = NULL;
    if (baseName == NULL)
	useBaseName = 0;
    else
	*baseName = NULL;
    if (!useBaseName && !useDirName) {
	/* would be pointless to continue -- must be error in call */
	return code;
    }
    lastSlash = strrchr(fullPath, '/');
    if (lastSlash != NULL) {
	/* then lastSlash points to the last path separator in fullPath */
	if (useDirName) {
	    dirNameLen = strlen(fullPath) - strlen(lastSlash);
	    *dirName = strdup(fullPath);
	    if (*dirName != NULL) {
		code++;
		/* Wastes some memory, but avoids needing libroken. */
		(*dirName)[dirNameLen] = '\0';
	    }
	}
	if (useBaseName) {
	    lastSlash++;
	    *baseName = strdup(lastSlash);
	    if (*baseName != NULL)
		code++;
	}
    } else {
	/* there are no path separators in fullPath -- it's just a baseName */
	if (useBaseName) {
	    *baseName = strdup(fullPath);
	    if (*baseName != NULL)
		code++;
	}
    }
    return code;
} /* BreakUpPath */

/*!
 * Get the VenusFid info available for the file at AFS path 'fullPath'.
 * Works without pioctls/afsd by using libafscp.  Analogous to
 * get_file_cell() in the previous iteration of afsio.
 *
 * \param[in]	fullPath	the file name
 * \param[out]	avfpp		pointer to Venus FID info to be filled in
 *
 * \post If the path resolves successfully (using afscp_ResolvePath),
 *       then vfpp will contain the Venus FID info (cell info plus
 *       AFSFid) of the last path segment in fullPath.
 */
static afs_int32
GetVenusFidByPath(char *fullPath, struct afscp_venusfid **avfpp)
{
    afs_int32 code = 0;

    if (fullPath == NULL) {
	return -1;
    }

    *avfpp = afscp_ResolvePath(fullPath);
    if (*avfpp == NULL) {
	if (afscp_errno == 0)
	    code = ENOENT;
	else
	    code = afscp_errno;
    }

    return code;
} /* GetVenusFidByPath */

/*!
 * Lock, or release the lock on, a file in AFS.
 *
 * \param[in]	spec		file path or FID
 * \param[in]	locktype	LockRead, LockWrite, or LockRelease
 * \param[in]	waittime	seconds to wait for an existing lock to be
 *				released; 0 waits indefinitely
 *
 * \return 0 on success, or an error code
 */
static int
lockFile(struct filespec *spec, int locktype, int waittime)
{
    afs_int32 code = 0;
    struct AFSFetchStatus OutStatus;
    struct afscp_venusfid *avfp = NULL;
    char *buf = 0;
    char ipv4_addr[16];

#ifdef AFS_NT40_ENV
    /* stdout on Windows defaults to _O_TEXT mode */
    _setmode(1, _O_BINARY);
#endif

    gettimeofday(&starttime, &Timezone);

    if (spec->type == FILESPEC_FID)
	code = GetVenusFidByFid(&spec->u.fid, 0, &avfp);
    else
	code = GetVenusFidByPath(spec->u.path, &avfp);
    if (code != 0) {
	struct filespec_buf fsbuf;
	afs_com_err(pnp, code, "(file not found: %s)",
		    FormatFileSpec(spec, &fsbuf));
	afscp_FreeFid(avfp);
	return code;
    }

retry:
    code = afscp_GetStatus(avfp, &OutStatus);
    if (code != 0) {
	struct filespec_buf fsbuf;
	afs_inet_ntoa_r(avfp->cell->fsservers[0]->addrs[0], ipv4_addr);
	afs_com_err(pnp, afscp_errno, "(failed to get status of file %s from"
		    "server %s, errno = %d)", FormatFileSpec(spec, &fsbuf),
		    ipv4_addr, afscp_errno);
	afscp_FreeFid(avfp);
	return code;
    }

    if (locktype != LockRelease) {
	while (OutStatus.lockCount != 0) {
	    code = afscp_WaitForCallback(avfp, waittime);
	    if ((code == -1) && (afscp_errno == ETIMEDOUT))
		break;
	    if ((code = afscp_GetStatus(avfp, &OutStatus)) != 0)
		break;
	}
    } else {
	if (OutStatus.lockCount == 0) {
	    code = -1;
	}
    }

    if (!code) {
	code = afscp_Lock(avfp, locktype);
	if ((code == -1) && (afscp_errno == EWOULDBLOCK))
	    goto retry;
    }
    afscp_FreeFid(avfp);

    if (buf != NULL)
	free(buf);

    if (code != 0)
	afs_com_err(pnp, afscp_errno, "(failed to change lock status: %d)", afscp_errno);

    return code;
} /* lockFile */

/*!
 * Read a file, or a directory, from AFS and write the data to stdout.
 *
 * \param[in]	spec	file path or FID
 * \param[in]	readDir	1 to read a directory, 0 to read a file
 * \param[in]	md5sum	1 to print the MD5 sum of the data to stderr
 *
 * \return 0 on success, or an error code
 */
static int
readFile(struct filespec *spec, int readDir, int md5sum)
{
    afs_int32 code = 0;
    struct AFSFetchStatus OutStatus;
    struct afscp_venusfid *avfp = NULL;
    afs_int64 Pos;
    afs_int32 len;
    afs_int64 length = 0, Len;
    int bytes;
    int worstCode = 0;
    char *buf = 0;
    char ipv4_addr[16];
    int bufflen = BUFFLEN;

#ifdef AFS_NT40_ENV
    /* stdout on Windows defaults to _O_TEXT mode */
    _setmode(1, _O_BINARY);
#endif

    gettimeofday(&starttime, &Timezone);

    if (md5sum)
	MD5_Init(&md5);

    if (spec->type == FILESPEC_FID)
	code = GetVenusFidByFid(&spec->u.fid, 0, &avfp);
    else
	code = GetVenusFidByPath(spec->u.path, &avfp);
    if (code != 0) {
	struct filespec_buf fsbuf;
	afscp_FreeFid(avfp);
	afs_com_err(pnp, code, "(file not found: %s)",
		    FormatFileSpec(spec, &fsbuf));
	return code;
    }

    if (readDir) {
	if ((avfp->fid.Vnode & 1) == 0) {
	    struct filespec_buf fsbuf;
	    code = ENOENT;
	    afs_com_err(pnp, code, "(%s is a file, not a directory)",
			FormatFileSpec(spec, &fsbuf));
	    afscp_FreeFid(avfp);
	    return code;
	}
    } else if (avfp->fid.Vnode & 1) {
	struct filespec_buf fsbuf;
	code = ENOENT;
	afs_com_err(pnp, code, "(%s is a directory, not a file)",
		    FormatFileSpec(spec, &fsbuf));
	afscp_FreeFid(avfp);
	return code;
    }

    code = afscp_GetStatus(avfp, &OutStatus);
    if (code != 0) {
	struct filespec_buf fsbuf;
	afs_inet_ntoa_r(avfp->cell->fsservers[0]->addrs[0], ipv4_addr);
	afs_com_err(pnp, afscp_errno, "(failed to get status of file %s from"
		    "server %s, errno = %d)", FormatFileSpec(spec, &fsbuf),
		    ipv4_addr, afscp_errno);
	afscp_FreeFid(avfp);
	return code;
    }

    gettimeofday(&opentime, &Timezone);
    if (verbose)
	fprintf(stderr, "Startup to find the file took %.3f sec.\n",
		time_elapsed(&starttime, &opentime));
    Len = OutStatus.Length_hi;
    Len <<= 32;
    Len += OutStatus.Length;
    ZeroInt64(Pos);
    buf = calloc(bufflen, sizeof(char));
    if (buf == NULL) {
	code = ENOMEM;
	afs_com_err(pnp, code, "(cannot allocate buffer)");
	afscp_FreeFid(avfp);
	return code;
    }
    length = Len;
    while (!code && NonZeroInt64(length)) {
	if (length > bufflen)
	    len = bufflen;
	else
	    len = (afs_int32) length;
	bytes = afscp_PRead(avfp, buf, len, Pos);
	if (bytes != len)
	    code = -3; /* what error name should we use here? */
	if (md5sum)
	    MD5_Update(&md5, buf, len);
	if (code == 0) {
	    len = write(1, buf, len); /* to stdout */
	    if (len == 0)
		code = errno;
	}
	length -= len;
	xfered += len;
	if (verbose)
	    printDatarate();
	Pos += len;
	worstCode = code;
    }
    afscp_FreeFid(avfp);

    gettimeofday(&readtime, &Timezone);
    if (md5sum)
	summarizeMD5(spec);
    if (verbose)
	summarizeDatarate(&readtime, "read");
    if (buf != NULL)
	free(buf);

    return worstCode;
} /* readFile */

/*!
 * Write data from stdin, or generated data, to a file in AFS.
 *
 * A file given by path is created if it does not exist. A file given by FID
 * must already exist, and is written in the RW volume.
 *
 * \param[in]	spec	file path or FID
 * \param[in]	append	1 to append to an existing file
 * \param[in]	force	1 to allow overwriting an existing file
 * \param[in]	md5sum	1 to print the MD5 sum of the data to stderr
 * \param[in]	synth	generate data instead of reading from stdin
 *
 * \return 0 on success, or an error code
 */
static int
writeFile(struct filespec *spec, int append, int force, int md5sum,
	  struct synthesize synth)
{
    afs_int32 code = 0;
    afs_int32 byteswritten;
    struct AFSFetchStatus OutStatus;
    struct AFSStoreStatus InStatus;
    struct afscp_venusfid *dirvfp = NULL, *newvfp = NULL;
    afs_int64 Pos;
    afs_int64 length, Len, offset = 0;
    afs_int64 bytes;
    int overWrite = 0;
    struct wbuf *bufchain = 0;
    struct wbuf *previous, *tbuf;
    char *dirName = NULL;
    char *baseName = NULL;
    char ipv4_addr[16];

#ifdef AFS_NT40_ENV
    /* stdin on Windows defaults to _O_TEXT mode */
    _setmode(0, _O_BINARY);
#endif
    memset(&InStatus, 0, sizeof(InStatus));

    if (spec->type == FILESPEC_FID) {
	code = GetVenusFidByFid(&spec->u.fid, 1, &newvfp);
	if (code != 0) {
	    afs_com_err(pnp, code, "(GetVenusFidByFid returned code %d)", code);
	    goto cleanup;
	}
    } else {
	code = GetVenusFidByPath(spec->u.path, &newvfp);
	if (code == 0) { /* file was found */
	    if (force)
		overWrite = 1;
	    else if (!append) {
		/*
		 * file cannot already exist if specified by path and not
		 * appending to it unless user forces overwrite
		 */
		code = EEXIST;
		afs_com_err(pnp, code, "(use -force to overwrite)");
		goto cleanup;
	    }
	} else { /* file not found */
	    if (append) {
		code = ENOENT;
		afs_com_err(pnp, code, "(cannot append to non-existent file)");
		goto cleanup;
	    }
	}
	if (!append && !overWrite) { /* must create a new file in this case */
	    if ( BreakUpPath(spec->u.path, &dirName, &baseName) != 2 ) {
		code = EINVAL;
		afs_com_err(pnp, code, "(must provide full AFS path)");
		goto cleanup;
	    }

	    code = GetVenusFidByPath(dirName, &dirvfp);
	    afscp_FreeFid(newvfp); /* release now-unneeded fid */
	    newvfp = NULL;
	    if (code != 0) {
		afs_com_err(pnp, code, "(is dir %s in AFS?)", dirName);
		goto cleanup;
	    }
	}
    }

    if ( (newvfp != NULL) && (newvfp->fid.Vnode & 1) ) {
	struct filespec_buf fsbuf;
	code = EISDIR;
	afs_com_err(pnp, code, "(%s is a directory, not a file)",
		    FormatFileSpec(spec, &fsbuf));
	goto cleanup;
    }
    gettimeofday(&starttime, &Timezone);

    InStatus.UnixModeBits = 0644;
    InStatus.Mask = AFS_SETMODE + AFS_FSYNC;
    if (newvfp == NULL) {
	code = afscp_CreateFile(dirvfp, baseName, &InStatus, &newvfp);
	if (code != 0) {
	    afs_com_err(pnp, afscp_errno,
		        "(could not create file %s in directory %lu.%lu.%lu)",
		        baseName, afs_printable_uint32_lu(dirvfp->fid.Volume),
		        afs_printable_uint32_lu(dirvfp->fid.Vnode),
		        afs_printable_uint32_lu(dirvfp->fid.Unique));
	    goto cleanup;
	}
    }
    code = afscp_GetStatus(newvfp, &OutStatus);
    if (code != 0) {
	struct filespec_buf fsbuf;
	afs_inet_ntoa_r(newvfp->cell->fsservers[0]->addrs[0], ipv4_addr);
	afs_com_err(pnp, afscp_errno, "(failed to get status of file %s from"
		    "server %s, errno = %d)", FormatFileSpec(spec, &fsbuf),
		    ipv4_addr, afscp_errno);
	goto cleanup;
    }

    if ( !append && !force &&
	 (OutStatus.Length != 0 || OutStatus.Length_hi !=0 ) ) {
	/*
	 * file exists, is of non-zero length, and we're not appending
	 * to it: user must force overwrite
	 * (covers fidwrite edge case)
	 */
	code = EEXIST;
	afs_com_err(pnp, code, "(use -force to overwrite)");
	goto cleanup;
    }

    if (append) {
	Pos = OutStatus.Length_hi;
	Pos = (Pos << 32) | OutStatus.Length;
    } else
	Pos = 0;
    previous = (struct wbuf *)&bufchain;
    if (md5sum)
	MD5_Init(&md5);

    /*
     * currently, these two while loops (1) read the whole source file in
     * before (2) writing any of it out, meaning that afsio can't deal with
     * files larger than the maximum amount of memory designated for
     * reading a file in (WRITEBUFLEN).
     * Consider going to a single loop, like in readFile(), though will
     * have implications on timing statistics (such as the "Startup to
     * find the file" time, below).
     */
    Len = 0;
    while (Len < WRITEBUFLEN) {
	tbuf = calloc(1, sizeof(struct wbuf));
	if (tbuf == NULL) {
	    if (!bufchain) {
		code = ENOMEM;
		afs_com_err(pnp, code, "(cannot allocate buffer)");
		goto cleanup;
	    }
	    break;
	}
	tbuf->buflen = BUFFLEN;
	if (synth.enabled) {
	    afs_int64 ll, l = tbuf->buflen;
	    if (l > synth.length)
		l = synth.length;
	    for (ll = 0; ll < l; ll += 4096) {
		sprintf(&tbuf->buf[ll], "Offset (0x%x, 0x%x)\n",
			(unsigned int)((offset + ll) >> 32),
			(unsigned int)((offset + ll) & 0xffffffff));
	    }
	    offset += l;
	    synth.length -= l;
	    tbuf->used = (afs_int32) l;
	} else
	    tbuf->used = read(0, &tbuf->buf, tbuf->buflen); /* from stdin */
	if (tbuf->used == 0) {
	    free(tbuf);
	    break;
	}
	if (md5sum)
	    MD5_Update(&md5, &tbuf->buf, tbuf->used);
	previous->next = tbuf;
	previous = tbuf;
	Len += tbuf->used;
    }
    gettimeofday(&opentime, &Timezone);
    if (verbose)
	fprintf(stderr, "Startup to find the file took %.3f sec.\n",
		time_elapsed(&starttime, &opentime));
    bytes = Len;
    while (!code && bytes) {
	Len = bytes;
	length = Len;
	if (Len) {
	    for (tbuf = bufchain; tbuf; tbuf = tbuf->next) {
		if (tbuf->used == 0)
		    break;
		byteswritten = afscp_PWrite(newvfp, tbuf->buf,
					    tbuf->used, Pos + xfered);
		if (byteswritten != tbuf->used) {
	            fprintf(stderr,"Only %d instead of %" AFS_INT64_FMT " bytes transferred by rx_Write()\n", byteswritten, length);
	            fprintf(stderr, "At %" AFS_UINT64_FMT " bytes from the end\n", length);
		    code = -4;
		    break;
		}
		xfered += tbuf->used;
		if (verbose)
		    printDatarate();
		length -= tbuf->used;
	    }
	}
	Pos += Len;
	bytes = 0;
	if (!code) {
	    for (tbuf = bufchain; tbuf; tbuf = tbuf->next) {
		tbuf->offset = 0;
		if (synth.enabled) {
		    afs_int64 ll, l = tbuf->buflen;
		    if (l > synth.length)
			l = synth.length;
		    for (ll = 0; ll < l; ll += 4096) {
			sprintf(&tbuf->buf[ll], "Offset (0x%x, 0x%x)\n",
				(unsigned int)((offset + ll) >> 32),
				(unsigned int)((offset + ll) & 0xffffffff));
		    }
		    offset += l;
		    synth.length -= l;
		    tbuf->used = (afs_int32) l;
		} else
		    tbuf->used = read(0, &tbuf->buf, tbuf->buflen); /* from stdin */
		if (!tbuf->used)
		    break;
		if (md5sum)
		    MD5_Update(&md5, &tbuf->buf, tbuf->used);
		Len += tbuf->used;
		bytes += tbuf->used;
	    }
	}
    }

    gettimeofday(&writetime, &Timezone);
    if (code) {
	afs_com_err(pnp, code, "(write failed with code %d)", code);
    } else if (verbose) {
	summarizeDatarate(&writetime, "write");
    }
    while (bufchain) {
	tbuf = bufchain;
	bufchain = tbuf->next;
	free(tbuf);
    }

    if (md5sum)
	summarizeMD5(spec);

cleanup:
    free(baseName);
    free(dirName);
    afscp_FreeFid(newvfp);
    afscp_FreeFid(dirvfp);
    return code;
} /* writeFile */
