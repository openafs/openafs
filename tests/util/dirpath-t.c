/*
 * Copyright 2026, Sine Nomine Associates and others.
 * All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR `AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include <afsconfig.h>
#include <afs/param.h>

#include <roken.h>

#include <afs/opr.h>
#include <afs/afsutil.h>
#include <tests/tap/basic.h>
#include "common.h"

/*
 * Expected paths are built from the dirpath.h directory and file name
 * macros, so they match whatever paths configure selected.
 */
#define dir_case(id, dir) \
    {AFSDIR_ ## id ## _ID, "AFSDIR_" #id, AFSDIR_ ## dir}
#define file_case(id, dir, file) \
    {AFSDIR_ ## id ## _ID, "AFSDIR_" #id, AFSDIR_ ## dir "/" AFSDIR_ ## file}

struct dirpath_case {
    afsdir_id_t id;
    const char *symbol;
    const char *expect;
};

static struct dirpath_case server_paths[] = {
    dir_case(USR_DIRPATH,                   CANONICAL_USR_DIRPATH),
    dir_case(SERVER_AFS_DIRPATH,            CANONICAL_SERVER_AFS_DIRPATH),

    /* Server configuration */
    dir_case(SERVER_ETC_DIRPATH,            SERVER_ETC_DIR),
    file_case(SERVER_THISCELL_FILEPATH,     SERVER_ETC_DIR, THISCELL_FILE),
    file_case(SERVER_CELLSERVDB_FILEPATH,   SERVER_ETC_DIR, CELLSERVDB_FILE),
    file_case(SERVER_KEY_FILEPATH,          SERVER_ETC_DIR, KEY_FILE),
    file_case(SERVER_EXT_KEY_FILEPATH,      SERVER_ETC_DIR, EXT_KEY_FILE),
    file_case(SERVER_RXKAD_KEYTAB_FILEPATH, SERVER_ETC_DIR, RXKAD_KEYTAB_FILE),
    file_case(SERVER_ULIST_FILEPATH,        SERVER_ETC_DIR, ULIST_FILE),
    file_case(SERVER_ROOTVOL_FILEPATH,      SERVER_ETC_DIR, ROOTVOL_FILE),
    file_case(SERVER_CONFIG_FILE_FILEPATH,  SERVER_ETC_DIR, SERVER_CONFIG_FILE),

    /* bosserver configuration */
    file_case(SERVER_BOZCONF_FILEPATH,      BOSCONFIG_DIR, BOZCONF_FILE),
    file_case(SERVER_BOZCONFNEW_FILEPATH,   BOSCONFIG_DIR, BOZCONFNEW_FILE),
    file_case(SERVER_BOZINIT_FILEPATH,      BOSCONFIG_DIR, BOZINIT_FILE),
    file_case(SERVER_BOZRXBIND_FILEPATH,    BOSCONFIG_DIR, BOZRXBIND_FILE),

    /* Server programs */
    dir_case(SERVER_BIN_DIRPATH,            SERVER_BIN_DIR),
    file_case(SERVER_BOSVR_FILEPATH,        BOSSERVER_DIR, BOSVR_FILE),

    /* Databases */
    dir_case(SERVER_DB_DIRPATH,             DB_DIR),
    file_case(SERVER_PRDB_FILEPATH,         DB_DIR, PRDB_FILE),
    file_case(SERVER_VLDB_FILEPATH,         DB_DIR, VLDB_FILE),
    file_case(SERVER_KADB_FILEPATH,         DB_DIR, KADB_FILE),

    /* Logs */
    dir_case(SERVER_LOGS_DIRPATH,           LOGS_DIR),
    file_case(SERVER_FILELOG_FILEPATH,      LOGS_DIR, FILELOG_FILE),
    file_case(SERVER_VOLSERLOG_FILEPATH,    LOGS_DIR, VOLSERLOG_FILE),
    file_case(SERVER_BOZLOG_FILEPATH,       LOGS_DIR, BOZLOG_FILE),
    file_case(SERVER_SLVGLOG_FILEPATH,      LOGS_DIR, SLVGLOG_FILE),
    file_case(SERVER_SALSRVLOG_FILEPATH,    LOGS_DIR, SALSRVLOG_FILE),
    file_case(SERVER_PTLOG_FILEPATH,        LOGS_DIR, PTLOG_FILE),
    file_case(SERVER_VLOG_FILEPATH,         LOGS_DIR, VLOG_FILE),
    file_case(SERVER_BUDBLOG_FILEPATH,      LOGS_DIR, BUDBLOG_FILE),
    file_case(SERVER_KALOG_FILEPATH,        LOGS_DIR, KALOG_FILE),
    file_case(SERVER_KALOGDB_FILEPATH,      LOGS_DIR, KALOGDB_FILE),
    file_case(SERVER_CORELOG_FILEPATH,      LOGS_DIR, CORE_FILE),

    /* Server local state */
    dir_case(SERVER_LOCAL_DIRPATH,          LOCAL_DIR),
    file_case(SERVER_NOAUTH_FILEPATH,       LOCAL_DIR, NOAUTH_FILE),
    file_case(SERVER_SYSID_FILEPATH,        LOCAL_DIR, SYSID_FILE),
    file_case(SERVER_OLDSYSID_FILEPATH,     LOCAL_DIR, OLDSYSID_FILE),
    file_case(SERVER_NETINFO_FILEPATH,      LOCAL_DIR, NETINFO_FILE),
    file_case(SERVER_NETRESTRICT_FILEPATH,  LOCAL_DIR, NETRESTRICT_FILE),
    file_case(SERVER_SLVGLOCK_FILEPATH,     LOCAL_DIR, SLVGLOCK_FILE),
    file_case(SERVER_FSSTATE_FILEPATH,      LOCAL_DIR, FSSTATE_FILE),
    file_case(SERVER_HOSTDUMP_FILEPATH,     LOCAL_DIR, HOSTDUMP_FILE),
    file_case(SERVER_CLNTDUMP_FILEPATH,     LOCAL_DIR, CLNTDUMP_FILE),
    file_case(SERVER_CBKDUMP_FILEPATH,      LOCAL_DIR, CBKDUMP_FILE),
    file_case(SERVER_AUDIT_FILEPATH,        LOCAL_DIR, AUDIT_FILE),

    /* Backup */
    dir_case(SERVER_BACKUP_DIRPATH,         BACKUP_DIR),
    file_case(SERVER_TAPECONFIG_FILEPATH,   BACKUP_DIR, TAPECONFIG_FILE),

    /* Obsolete */
    dir_case(SERVER_CORES_DIRPATH,          CORES_DIR),
    file_case(SERVER_NTPD_FILEPATH,         SERVER_BIN_DIR, NTPD_FILE),
    file_case(SERVER_SALVAGER_FILEPATH,     SERVER_BIN_DIR, SALVAGER_FILE),
    file_case(SERVER_SALSRV_FILEPATH,       SERVER_BIN_DIR, SALSRV_FILE),
    file_case(SERVER_KCONF_FILEPATH,        SERVER_ETC_DIR, KCONF_FILE),
    file_case(SERVER_KRB_EXCL_FILEPATH,     SERVER_ETC_DIR, KRB_EXCL_FILE),
    dir_case(SERVER_MIGRATE_DIRPATH,        MIGR_DIR),
    dir_case(SERVER_BIN_FILE_DIRPATH,       BIN_FILE_DIR),
    file_case(SERVER_MIGRATELOG_FILEPATH,   MIGR_DIR, MIGRATE_LOGNAME),
    file_case(SERVER_WEIGHTING_CONSTANTS_FILEPATH,
	      MIGR_DIR, WEIGHTINGCONST_FILE),
    file_case(SERVER_THRESHOLD_CONSTANTS_FILEPATH,
	      MIGR_DIR, THRESHOLDCONST_FILE),
};
#define N_SERVER_PATHS (sizeof(server_paths) / sizeof(*server_paths))

/*
 * On Darwin, initDirPathArray() uses /var/db/openafs, where the macOS
 * installer package puts the client files, in place of the configured
 * client dirs whenever /var/db/openafs exists. The results depend on what
 * is installed on the test machine, so these are not checked on Darwin.
 */
static struct dirpath_case client_paths[] = {
    dir_case(CLIENT_DATA_DIRPATH,           DATA_DIR),

    /* Client configuration */
    dir_case(CLIENT_ETC_DIRPATH,            CLIENT_ETC_DIR),
    file_case(CLIENT_CELLSERVDB_FILEPATH,   CLIENT_ETC_DIR, CELLSERVDB_FILE),
    file_case(CLIENT_NETINFO_FILEPATH,      CLIENT_ETC_DIR, NETINFO_FILE),
    file_case(CLIENT_NETRESTRICT_FILEPATH,  CLIENT_ETC_DIR, NETRESTRICT_FILE),
    file_case(CLIENT_CONFIG_FILE_FILEPATH,  CLIENT_ETC_DIR, CLIENT_CONFIG_FILE),

    /* Obsolete */
    dir_case(CLIENT_VICE_DIRPATH,           CANONICAL_CLIENT_VICE_DIRPATH),
    file_case(CLIENT_THISCELL_FILEPATH,     CLIENT_ETC_DIR, THISCELL_FILE),
    file_case(CLIENT_CELLALIAS_FILEPATH,    CLIENT_ETC_DIR, CELLALIAS_FILE),
};
#define N_CLIENT_PATHS (sizeof(client_paths) / sizeof(*client_paths))

static void
test_initAFSDirPath(void)
{
    unsigned int status;

    status = initAFSDirPath();
    ok((status & AFSDIR_CLIENT_PATHS_OK) != 0, "client paths initialized");
    ok((status & AFSDIR_SERVER_PATHS_OK) != 0, "server paths initialized");
}

static void
test_afs_getDirPath(void)
{
    int tc_i;
    struct dirpath_case *tc;
    const char *path;

    /* Verify we have a test case for each path string. */
    opr_StaticAssert(
	(N_SERVER_PATHS + N_CLIENT_PATHS) == AFSDIR_PATHSTRING_MAX);

    for (afstest_Scan(server_paths, tc, tc_i)) {
	path = afs_getDirPath(tc->id);
	is_string(tc->expect, path, "%s (%d) %s", tc->symbol, (int)tc->id,
		  path);
    }

#ifdef AFS_DARWIN_ENV
    /* See the comment above client_paths. */
    skip_block(N_CLIENT_PATHS, "client paths depend on /var/db/openafs");
#else
    for (afstest_Scan(client_paths, tc, tc_i)) {
	path = afs_getDirPath(tc->id);
	is_string(tc->expect, path, "%s (%d) %s", tc->symbol, (int)tc->id,
		  path);
    }
#endif
}

static void
test_ConstructLocalPath(void)
{
    int tc_i;
    int code;
    char *got;
    struct {
	const char *cpath;
	const char *relativeTo;
	const char *expect;
    } *tc, test_cases[] = {
	{"fred", "/reldir", "/reldir/fred"},
	{"/fred", "/reldir", "/fred"},
	{"  fred", "/reldir", "/reldir/fred"},
	{"fred//barney/", "/reldir", "/reldir/fred/barney"},
	{"", "/reldir", "/reldir"},
	{"", "", "/"},

	/* Canonical server paths are translated to the configured dirs. */
	{"/usr/afs/bin/fred", "/reldir", AFSDIR_SERVER_BIN_DIR "/fred"},
	{"/usr/afs/etc/fred", "/reldir", AFSDIR_SERVER_ETC_DIR "/fred"},
	{"/usr/afs/logs/fred", "/reldir", AFSDIR_LOGS_DIR "/fred"},
	{"/usr/afs/local/fred", "/reldir", AFSDIR_LOCAL_DIR "/fred"},
	{"/usr/afs/bin", "/reldir", AFSDIR_SERVER_BIN_DIR},
	{"fred", "/usr/afs/bin", AFSDIR_SERVER_BIN_DIR "/fred"},
	{"fred", "/usr/afs/etc", AFSDIR_SERVER_ETC_DIR "/fred"},
	{"fred", "/usr/afs/logs", AFSDIR_LOGS_DIR "/fred"},
	{"fred", "/usr/afs/local", AFSDIR_LOCAL_DIR "/fred"},

	/* Other canonical paths are not translated. */
	{"/usr/afs/db/fred", "/reldir", "/usr/afs/db/fred"},
	{"fred", "/usr/afs/db", "/usr/afs/db/fred"},
    };

    got = "unset";
    code = ConstructLocalPath(NULL, "/reldir", &got);
    is_int(ENOENT, code, "ConstructLocalPath(NULL) fails with ENOENT");
    ok(got == NULL, "ConstructLocalPath(NULL) sets path to NULL");

    for (afstest_Scan(test_cases, tc, tc_i)) {
	got = NULL;
	ConstructLocalPath(tc->cpath, tc->relativeTo, &got);
	is_string(tc->expect, got, "ConstructLocalPath(\"%s\", \"%s\") %s",
		  tc->cpath, tc->relativeTo, got != NULL ? got : "(null)");
	free(got);
    }
}

static void
test_ConstructLocalBinPath(void)
{
    int tc_i;
    char *got;
    struct {
	const char *cpath;
	const char *expect;
    } *tc, test_cases[] = {
	{"fred", AFSDIR_SERVER_BIN_DIR "/fred"},
	{"/fred", "/fred"},
	{"/usr/afs/bin/fred", AFSDIR_SERVER_BIN_DIR "/fred"},
    };

    for (afstest_Scan(test_cases, tc, tc_i)) {
	got = NULL;
	ConstructLocalBinPath(tc->cpath, &got);
	is_string(tc->expect, got, "ConstructLocalBinPath(\"%s\") %s",
		  tc->cpath, got != NULL ? got : "(null)");
	free(got);
    }
}

static void
test_ConstructLocalLogPath(void)
{
    int tc_i;
    char *got;
    struct {
	const char *cpath;
	const char *expect;
    } *tc, test_cases[] = {
	{"fred", AFSDIR_LOGS_DIR "/fred"},
	{"/fred", "/fred"},
	{"/usr/afs/logs/fred", AFSDIR_LOGS_DIR "/fred"},
    };

    for (afstest_Scan(test_cases, tc, tc_i)) {
	got = NULL;
	ConstructLocalLogPath(tc->cpath, &got);
	is_string(tc->expect, got, "ConstructLocalLogPath(\"%s\") %s",
		  tc->cpath, got != NULL ? got : "(null)");
	free(got);
    }
}

int
main(int argc, char **argv)
{
    plan(94);

    test_initAFSDirPath();
    test_afs_getDirPath();
    test_ConstructLocalPath();
    test_ConstructLocalBinPath();
    test_ConstructLocalLogPath();

    return 0;
}
