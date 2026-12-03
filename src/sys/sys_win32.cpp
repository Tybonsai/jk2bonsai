#include <winsock2.h>
#include <windows.h>
#include <float.h>
#include <io.h>
#include <shlobj.h>
#include <Shobjidl.h>
#include <mv_setup.h>
#include <signal.h>
#include <string>
#include "con_local.h"
#include "../qcommon/vm_local.h"
#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"
#ifdef _MSC_VER
#include <StackWalker.h>
#endif

void Sys_CrashSignalHandler(int signal);

char *Sys_GetCurrentUser( void )
{
	static char s_userName[1024];
	DWORD size = sizeof( s_userName );


	if ( !GetUserNameA( s_userName, &size ) )
		strcpy( s_userName, "player" );

	if ( !s_userName[0] )
	{
		strcpy( s_userName, "player" );
	}

	return s_userName;
}

#ifdef INSTALLED
/*
The installed build (a folder of its own, made by the installer):

- the program's folder is where the executable is, whatever folder it was started from;
- settings, downloads, screenshots and mods are kept there too, in its base folder and the mod
  folders beside it, so that one folder is the whole game as the player has set it up. Where that
  folder cannot be written (Program Files) they go to the user's documents instead;
- Jedi Knight II's own files (base/assets0, 1, 2 and 5.pk3) are read where the game is installed,
  and nothing else of that folder is. Its place is the one line of jk2path.txt in the program's
  folder, which the installer writes: the game's GameData folder, or the folder GameData is in.
  Without the file, or with one that names no such folder: the place the game's own installer
  (CD or Steam) recorded in the registry.
*/
static const char *Sys_ProgramPath(void) {
	static char path[MAX_OSPATH];

	if (!path[0]) {
		DWORD	len = GetModuleFileNameA(NULL, path, sizeof(path));
		char	*slash = len > 0 && len < sizeof(path) ? strrchr(path, '\\') : NULL;

		if (!slash) {
			path[0] = 0;
			return Sys_Cwd();
		}
		*slash = 0;
	}
	return path;
}

// Whether files can be made in a folder. The folder is made if it is not there.
static qboolean Sys_FolderWritable(const char *folder) {
	char	test[MAX_OSPATH];
	HANDLE	file;

	CreateDirectoryA(folder, NULL);
	Com_sprintf(test, sizeof(test), "%s\\writetest-%u.tmp", folder, (unsigned)GetCurrentProcessId());
	file = CreateFileA(test, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
	if (file == INVALID_HANDLE_VALUE) {
		return qfalse;
	}
	CloseHandle(file);
	return qtrue;
}

static qboolean Sys_HasAssets(const char *gameData) {
	char	test[MAX_OSPATH];

	Com_sprintf(test, sizeof(test), "%s\\base\\assets0.pk3", gameData);
	return (qboolean)(GetFileAttributesA(test) != INVALID_FILE_ATTRIBUTES);
}

// The game's GameData folder as jk2path.txt names it; qfalse if it names none
static qboolean Sys_RecordedAssetsPath(char *out, int outSize) {
	char	line[MAX_OSPATH];
	char	*start, *end;
	FILE	*f = fopen(va("%s\\jk2path.txt", Sys_ProgramPath()), "r");

	if (!f) {
		return qfalse;
	}
	line[0] = 0;
	fgets(line, sizeof(line), f);
	fclose(f);
	// (the line without what surrounds a path: spaces, quotes, the line's end, a last separator)
	start = line;
	while (*start == ' ' || *start == '\t' || *start == '"') {
		start++;
	}
	end = start + strlen(start);
	while (end > start && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t' || end[-1] == '"'
		|| end[-1] == '\\' || end[-1] == '/')) {
		*--end = 0;
	}
	if (!start[0]) {
		return qfalse;
	}
	if (Sys_HasAssets(start)) {
		Q_strncpyz(out, start, outSize);
		return qtrue;
	}
	Com_sprintf(out, outSize, "%s\\GameData", start);
	return Sys_HasAssets(out);
}
#endif

char *Sys_DefaultHomePath(void) {
#if !defined(PORTABLE)
	char szPath[MAX_PATH];
	static char homePath[MAX_OSPATH];

	if (homePath[0]) {
		return homePath;
	}
	// the program's folder where it can be written, see above
	if (Sys_FolderWritable(va("%s\\base", Sys_ProgramPath()))) {
		Q_strncpyz(homePath, Sys_ProgramPath(), sizeof(homePath));
		return homePath;
	}

	if (!SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, 0, szPath))) {
		Com_Printf("Unable to detect CSIDL_PERSONAL\n");
		return NULL;
	}

	Com_sprintf(homePath, sizeof(homePath), "%s%cjk2bonsai", szPath, PATH_SEP);
	return homePath;
#else
	return Sys_Cwd();
#endif
}

// read the path from the registry on windows... steam also sets it, but with "InstallPath" instead of "Install Path"
char *Sys_DefaultAssetsPath() {
#ifdef INSTALLED
	HKEY hKey;
	static char installPath[MAX_OSPATH];
	DWORD installPathSize;

	// where the installer was told the game is
	if (Sys_RecordedAssetsPath(installPath, sizeof(installPath))) {
		return installPath;
	}

	// force 32bit registry
	if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\LucasArts Entertainment Company LLC\\Star Wars JK II Jedi Outcast\\1.0",
		0, KEY_WOW64_32KEY|KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
		return NULL;
	}

	installPathSize = sizeof(installPath);
	if (RegQueryValueExA(hKey, "Install Path", NULL, NULL, (LPBYTE)installPath, &installPathSize) != ERROR_SUCCESS) {
		if (RegQueryValueExA(hKey, "InstallPath", NULL, NULL, (LPBYTE)installPath, &installPathSize) != ERROR_SUCCESS) {
			RegCloseKey(hKey);
			return NULL;
		}
	}

	RegCloseKey(hKey);
	Q_strcat(installPath, sizeof(installPath), "\\GameData");
	return installPath;
#else
	return Sys_Cwd();
#endif
}

// read the path from the registry on windows... apply the same workaround for the InstallPath as for jk2
char *Sys_DefaultAssetsPathJKA() {
#ifdef INSTALLED
	HKEY hKey;
	static char installPath[MAX_OSPATH];
	DWORD installPathSize;

	// force 32bit registry
	if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\LucasArts\\Star Wars Jedi Knight Jedi Academy\\1.0",
		0, KEY_WOW64_32KEY|KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
		return NULL;
	}

	installPathSize = sizeof(installPath);
	if (RegQueryValueExA(hKey, "Install Path", NULL, NULL, (LPBYTE)installPath, &installPathSize) != ERROR_SUCCESS) {
		if (RegQueryValueExA(hKey, "InstallPath", NULL, NULL, (LPBYTE)installPath, &installPathSize) != ERROR_SUCCESS) {
			RegCloseKey(hKey);
			return NULL;
		}
	}

	RegCloseKey(hKey);
	Q_strcat(installPath, sizeof(installPath), "\\GameData");
	return installPath;
#else
	return NULL;
#endif
}

char *Sys_DefaultInstallPath(void)
{
#ifdef INSTALLED
	return (char *)Sys_ProgramPath();
#else
	return Sys_Cwd();
#endif
}

void Sys_Sleep(int msec) {
	if (msec == 0)
		return;

#ifdef DEDICATED
	if (msec < 0)
		WaitForSingleObject(GetStdHandle(STD_INPUT_HANDLE), INFINITE);
	else
		WaitForSingleObject(GetStdHandle(STD_INPUT_HANDLE), msec);
#else
	// Client Sys_Sleep doesn't support waiting on stdin
	if (msec < 0)
		return;

	Sleep(msec);
#endif
}

/*
==============================================================

DIRECTORY SCANNING

==============================================================
*/

#define	MAX_FOUND_FILES	0x1000

static void Sys_ListFilteredFiles(const char *basedir, char *subdirs, char *filter, const char **psList, int *numfiles) {
	char		search[MAX_OSPATH], newsubdirs[MAX_OSPATH];
	char		filename[MAX_OSPATH];
	HANDLE		findhandle;
	WIN32_FIND_DATAA findinfo;

	if (*numfiles >= MAX_FOUND_FILES - 1) {
		return;
	}

	if (strlen(subdirs)) {
		Com_sprintf(search, sizeof(search), "%s\\%s\\*", basedir, subdirs);
	} else {
		Com_sprintf(search, sizeof(search), "%s\\*", basedir);
	}

	findhandle = FindFirstFileA(search, &findinfo);
	if (findhandle == INVALID_HANDLE_VALUE) {
		return;
	}

	do {
		if (findinfo.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (Q_stricmp(findinfo.cFileName, ".") && Q_stricmp(findinfo.cFileName, "..")) {
				if (strlen(subdirs)) {
					Com_sprintf(newsubdirs, sizeof(newsubdirs), "%s\\%s", subdirs, findinfo.cFileName);
				} else {
					Com_sprintf(newsubdirs, sizeof(newsubdirs), "%s", findinfo.cFileName);
				}
				Sys_ListFilteredFiles(basedir, newsubdirs, filter, psList, numfiles);
			}
		}
		if (*numfiles >= MAX_FOUND_FILES - 1) {
			break;
		}
		Com_sprintf(filename, sizeof(filename), "%s\\%s", subdirs, findinfo.cFileName);
		if (!Com_FilterPath(filter, filename, qfalse))
			continue;
		psList[*numfiles] = CopyString(filename, TAG_LISTFILES);
		(*numfiles)++;
	} while (FindNextFileA(findhandle, &findinfo) != 0);

	FindClose(findhandle);
}

/*
================
Sys_ListFiles

Both level pointers in return value must be freed using Z_Free()
unless they are NULL pointers
================
*/
const char **Sys_ListFiles(const char *directory, const char *extension, char *filter, int *numfiles, qboolean wantsubs) {
	char		search[MAX_OSPATH];
	int			nfiles;
	const char	**listCopy;
	const char	*list[MAX_FOUND_FILES];
	HANDLE		findhandle;
	WIN32_FIND_DATAA findinfo;
	int			flag;
	int			i;

	if (filter) {

		nfiles = 0;
		Sys_ListFilteredFiles(directory, "", filter, list, &nfiles);

		list[nfiles] = 0;
		*numfiles = nfiles;

		if (!nfiles)
			return NULL;

		listCopy = (const char **)Z_Malloc((nfiles + 1) * sizeof(*listCopy), TAG_LISTFILES);
		for (i = 0; i < nfiles; i++) {
			listCopy[i] = list[i];
		}
		listCopy[i] = NULL;

		return listCopy;
	}

	if (!extension) {
		extension = "";
	}

	// passing a slash as extension will find directories
	if (extension[0] == '/' && extension[1] == 0) {
		extension = "";
		flag = 0;
	} else {
		flag = FILE_ATTRIBUTE_DIRECTORY;
	}

	Com_sprintf(search, sizeof(search), "%s\\*%s", directory, extension);

	// search
	nfiles = 0;

	findhandle = FindFirstFileA(search, &findinfo);
	if (findhandle == INVALID_HANDLE_VALUE) {
		*numfiles = 0;
		return NULL;
	}

	do {
		if ((!wantsubs && flag ^ (findinfo.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) || (wantsubs && findinfo.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
			if (nfiles == MAX_FOUND_FILES - 1) {
				break;
			}
			list[nfiles] = CopyString(findinfo.cFileName, TAG_LISTFILES);
			nfiles++;
		}
	} while (FindNextFileA(findhandle, &findinfo) != 0);

	list[nfiles] = 0;

	FindClose(findhandle);

	// return a copy of the list
	*numfiles = nfiles;

	if (!nfiles) {
		return NULL;
	}

	listCopy = (const char **)Z_Malloc((nfiles + 1) * sizeof(*listCopy), TAG_LISTFILES);
	for (i = 0; i < nfiles; i++) {
		listCopy[i] = list[i];
	}
	listCopy[i] = NULL;

	return listCopy;
}

void	Sys_FreeFileList(const char **psList) {
	int		i;

	if (!psList) {
		return;
	}

	for (i = 0; psList[i]; i++) {
		Z_Free((void *)psList[i]);
	}

	Z_Free(psList);
}

/*
==============
Sys_Cwd
==============
*/
char *Sys_Cwd(void) {
	static char cwd[MAX_OSPATH];
	GetCurrentDirectoryA(sizeof(cwd), cwd);
	return cwd;
}

/*
=================
Sys_UnloadModuleLibrary
=================
*/
void Sys_UnloadModuleLibrary(void *dllHandle) {
	if (!dllHandle) {
		return;
	}

	if (!FreeLibrary((HMODULE)dllHandle)) {
		Com_Error(ERR_FATAL, "Sys_UnloadDll FreeLibrary failed");
	}
}

/*
=================
Sys_LoadModuleLibrary

Used to load a module (jk2mpgame, cgame, ui) dll
=================
*/
void *Sys_LoadModuleLibrary(const char *name, qboolean mvOverride, VM_EntryPoint_t *entryPoint, intptr_t(QDECL *systemcalls)(intptr_t, ...)) {
	HMODULE	libHandle;
	void	(QDECL *dllEntry)(intptr_t(QDECL *syscallptr)(intptr_t, ...));
	const char	*path, *filePath;
	char	filename[MAX_QPATH];

	Com_sprintf(filename, sizeof(filename), "%s_" ARCH_STRING "." LIBRARY_EXTENSION, name);

	if (!mvOverride) {
		path = Cvar_VariableString("fs_basepath");
		filePath = FS_BuildOSPath(path, NULL, filename);

		Com_DPrintf("Loading module: %s...", filePath);
		libHandle = LoadLibraryA(filePath);
		if (!libHandle) {
			Com_DPrintf(" failed!\n");
			path = Cvar_VariableString("fs_homepath");
			filePath = FS_BuildOSPath(path, NULL, filename);

			Com_DPrintf("Loading module: %s...", filePath);
			libHandle = LoadLibraryA(filePath);
			if (!libHandle) {
				Com_DPrintf(" failed!\n");
				return NULL;
			} else {
				Com_DPrintf(" success!\n");
			}
		} else {
			Com_DPrintf(" success!\n");
		}
	} else {
		char dllPath[MAX_PATH];
		path = Cvar_VariableString("fs_basepath");
		Com_sprintf(dllPath, sizeof(dllPath), "%s\\%s", path, filename);

		Com_DPrintf("Loading module: %s...", dllPath);
		libHandle = LoadLibraryA(dllPath);
		if (!libHandle) {
			Com_DPrintf(" failed!\n");
			return NULL;
		} else {
			Com_DPrintf(" success!\n");
		}
	}

	dllEntry = (void (QDECL *)(intptr_t(QDECL *)(intptr_t, ...)))GetProcAddress(libHandle, "dllEntry");
	*entryPoint = (VM_EntryPoint_t)GetProcAddress(libHandle, "vmMain");

	if (!*entryPoint) {
		Com_DPrintf("Could not find vmMain in %s\n", filename);
		FreeLibrary(libHandle);
		return NULL;
	}

	if (!dllEntry) {
		Com_DPrintf("Could not find dllEntry in %s\n", filename);
		FreeLibrary(libHandle);
		return NULL;
	}

	dllEntry(systemcalls);

	return libHandle;
}

/*
==============
Sys_Mkdir
==============
*/
qboolean Sys_Mkdir(const char *path) {
	if (!CreateDirectoryA(path, NULL)) {
		if (GetLastError() != ERROR_ALREADY_EXISTS)
			return qfalse;
	}
	return qtrue;
}

/*
================
Sys_Milliseconds
================
*/
int Sys_Milliseconds(bool baseTime) {
	static int sys_timeBase = timeGetTime();
	int			sys_curtime;

	sys_curtime = timeGetTime();
	if (!baseTime) {
		sys_curtime -= sys_timeBase;
	}

	return sys_curtime;
}

int Sys_Milliseconds2(void) {
	return Sys_Milliseconds(false);
}

static UINT timerResolution = 0;

ITaskbarList3 *win_taskbar;

// Max open file descriptors. Mostly used by pk3 files with
// MAX_SEARCH_PATHS limit.
#define MAX_OPEN_FILES	4096

void Sys_PlatformInit(int argc, char *argv[]) {
	TIMECAPS ptc;
	if (timeGetDevCaps(&ptc, sizeof(ptc)) == MMSYSERR_NOERROR)
	{
		timerResolution = ptc.wPeriodMin;

		if (timerResolution > 1)
		{
			Com_Printf("Warning: Minimum supported timer resolution is %ums "
				"on this system, recommended resolution 1ms\n", timerResolution);
		}

		timeBeginPeriod(timerResolution);
	} else {
		timerResolution = 0;
	}

	// raise open file limit to allow more pk3 files
	int maxfds = MAX_OPEN_FILES;

	for (int i = 1; i + 1 < argc; i++) {
		if (!Q_stricmp(argv[i], "-maxfds")) {
			maxfds = atoi(argv[i + 1]);
		}
	}

	maxfds = _setmaxstdio(maxfds);

	if (maxfds == -1) {
		Com_Printf("Warning: Failed to increase open file limit. %s\n", strerror(errno));
	}

#ifndef DEDICATED
	// Win7+ Taskbar features
	CoInitialize(NULL);
	CoCreateInstance(CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, IID_ITaskbarList3, (void **)&win_taskbar);
#endif
}

void Sys_SetTaskbarState(void *win_handle, tbstate_t state, uint64_t current, uint64_t total) {
	if (!win_taskbar) return;

	HWND hwnd = (HWND)win_handle;

	switch (state) {
	case TBS_NORMAL:
		win_taskbar->SetProgressState(hwnd, TBPF_NOPROGRESS);
		break;
	case TBS_ERROR:
		win_taskbar->SetProgressValue(hwnd, 100, 100);
		win_taskbar->SetProgressState(hwnd, TBPF_ERROR);
		break;
	case TBS_INDETERMINATE:
		win_taskbar->SetProgressState(hwnd, TBPF_INDETERMINATE);
		break;
	case TBS_PROGRESS:
		win_taskbar->SetProgressState(hwnd, TBPF_NORMAL);
		win_taskbar->SetProgressValue(hwnd, current, total);
		break;
	case TBS_NOTIFY:
		FlashWindow(hwnd, FALSE);
		break;
	}
}

int Sys_FLock(int fd, flockCmd_t cmd, qboolean nb) {
	HANDLE h = (HANDLE) _get_osfhandle(fd);
	OVERLAPPED ovlp = { 0 };
	DWORD lower = 1;
	DWORD upper = 0;
	DWORD flags = 0;
	int res;

	if (h == INVALID_HANDLE_VALUE) {
		return -1;
	}

	if (nb) {
		flags |= LOCKFILE_FAIL_IMMEDIATELY;
	}

	switch (cmd) {
	case FLOCK_EX:
		flags |= LOCKFILE_EXCLUSIVE_LOCK;
		// fall-through
	case FLOCK_SH:
		res = LockFileEx(h, flags, 0, lower, upper, &ovlp);
		break;
	case FLOCK_UN:
		res = UnlockFile(h, 0, 0, lower, upper);
		break;
	}

	return res ? 0 : -1;
}

void Sys_PrintBacktrace(void) {}

void Sys_PlatformExit(void)
{
	if (timerResolution)
		timeEndPeriod(timerResolution);
}


// from ioq3 requires sse
// i do not care about processors without sse
#ifdef __GNUC__
#if idx64
  #define EAX "%%rax"
  #define EBX "%%rbx"
  #define ESP "%%rsp"
  #define EDI "%%rdi"
#else
  #define EAX "%%eax"
  #define EBX "%%ebx"
  #define ESP "%%esp"
  #define EDI "%%edi"
#endif

static unsigned char ssemask[16] __attribute__((aligned(16))) = {
	"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x00\x00\x00"
};

void Sys_SnapVector(vec3_t vec) {
	__asm__ volatile
	(
		"movaps (%0), %%xmm1\n"
		"movups (%1), %%xmm0\n"
		"movaps %%xmm0, %%xmm2\n"
		"andps %%xmm1, %%xmm0\n"
		"andnps %%xmm2, %%xmm1\n"
		"cvtps2dq %%xmm0, %%xmm0\n"
		"cvtdq2ps %%xmm0, %%xmm0\n"
		"orps %%xmm1, %%xmm0\n"
		"movups %%xmm0, (%1)\n"
		:
		: "r" (ssemask), "r" (vec)
		: "memory", "%xmm0", "%xmm1", "%xmm2"
	);

}
#endif

/*
==============================================================

Crash Handling

==============================================================
*/
#if defined(_MSC_VER) && !defined(_DEBUG)

DWORD exception_type;
std::string callstack_str, modules_str;

class MVStackWalker : public StackWalker
{
public:
	MVStackWalker() : StackWalker(RetrieveSymbol | RetrieveLine | SymBuildPath, VM_SymbolForCompiledPointer) {}
protected:
	virtual void OnOutput(LPCSTR szText) {
		switch (otype) {
		case OutputType::OTYPE_MODULE:
			modules_str.append(szText);
			break;
		case OutputType::OTYPE_CALLSTACK:
			callstack_str.append(szText);
			break;
		}
	}

	virtual void OnDbgHelpErr(LPCSTR szFuncName, DWORD gle, DWORD64 addr) {}
};

LONG WINAPI Sys_NoteException(EXCEPTION_POINTERS* pExp, DWORD dwExpCode) {
	callstack_str.clear();
	modules_str.clear();
	exception_type = dwExpCode;

	MVStackWalker sw;
	sw.ShowCallstack(GetCurrentThread(), pExp->ContextRecord);

	return EXCEPTION_EXECUTE_HANDLER;
}

void Sys_WriteCrashlog() {
	time_t		rawtime;
	char		timeStr[32];
	char		crashlogName[MAX_OSPATH];
	char		*path;
	FILE		*f = NULL;

	time(&rawtime);
	strftime(timeStr, sizeof(timeStr), "%Y-%m-%d_%H-%M-%S", localtime(&rawtime)); // or gmtime
	Com_sprintf(crashlogName, sizeof(crashlogName), "crashlog-%s.txt", timeStr);
	path = FS_BuildOSPath(Sys_DefaultHomePath(), crashlogName);

	FS_CreatePath(Sys_DefaultHomePath());
	f = fopen(path, "wb");

	if (f == NULL) {
		f = fopen(crashlogName, "wb");
		path = crashlogName;
	}

	if (f == NULL) {
		f = stderr;
		path = "stderr";
	}

	fprintf(f, "---jk2bonsai Crashlog-------------------\n");
	fprintf(f, "Date:               %s", ctime(&rawtime));
	fprintf(f, "Build Version:      jk2bonsai " BONSAI_VERSION ", JK2MV " JK2MV_VERSION "\n");
#if defined(PORTABLE)
	fprintf(f, "Build Type:         Portable");
#else
	fprintf(f, "Build Type:         Installed");
#endif
#if defined(DEDICATED)
	fprintf(f, ", Dedicated\n");
#else
	fprintf(f, ", Client\n");
#endif
	fprintf(f, "Build Date:         " __DATE__ " " __TIME__ "\n");
	fprintf(f, "Build Platform:     " PLATFORM_STRING "\n");

	fprintf(f, "\n");

	fprintf(f, "Exception Type: ");
	switch (exception_type) {
	case EXCEPTION_ACCESS_VIOLATION:         fprintf(f, "Access Violation"); break;
	case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    fprintf(f, "Range Check"); break;
	case EXCEPTION_BREAKPOINT:               fprintf(f, "Breakpoint"); break;
	case EXCEPTION_DATATYPE_MISALIGNMENT:    fprintf(f, "Datatype misaligment"); break;
	case EXCEPTION_ILLEGAL_INSTRUCTION:      fprintf(f, "Illegal instruction"); break;
	case EXCEPTION_INT_DIVIDE_BY_ZERO:       fprintf(f, "Divide by zero"); break;
	case EXCEPTION_INT_OVERFLOW:             fprintf(f, "Integer overflow"); break;
	case EXCEPTION_PRIV_INSTRUCTION:         fprintf(f, "Privileged instruction"); break;
	case EXCEPTION_STACK_OVERFLOW:           fprintf(f, "Stack overflow"); break;
	default: fprintf(f, "Unknown (%d)", exception_type);
	}
	fprintf(f, "\n");

	fprintf(f, "\n");
	fprintf(f, "\n");

	fprintf(f, "---Modules------------------------------\n");
	fprintf(f, modules_str.c_str());

	fprintf(f, "\n");
	fprintf(f, "\n");

	fprintf(f, "---Callstack----------------------------\n");
	fprintf(f, callstack_str.c_str());

	fprintf(f, "\n");
	fprintf(f, "\n");

	fprintf(f, "---Console Log--------------------------\n");
	ConsoleLogWriteOut(f);

	fclose(f);

	char *err_msg = va("jk2bonsai just crashed. :( Sorry for that.\n\n"
		"A crashlog has been written to the file %s.\n\n"
		"If you think this needs to be fixed, send this file to the jk2bonsai developers.", path);
#ifndef DEDICATED
	MessageBoxA(NULL, err_msg, "jk2bonsai Crashed", MB_OK | MB_ICONERROR | MB_TOPMOST);
#else
	fprintf(stderr, err_msg);
#endif
}

#endif

/*
===============
Sys_ResolvePath
===============
*/
const char *Sys_ResolvePath( const char *path )
{
	static char resolvedPath[MAX_PATH];

	if ( !GetFullPathNameA((LPCSTR)path, sizeof(resolvedPath), (LPSTR)resolvedPath, NULL) )
		return "";

	return resolvedPath;
}

/*
===============
Sys_RealPath
===============
*/

typedef DWORD (WINAPI *_GetFinalPathNameByHandleA)( _In_ HANDLE, _Out_writes_(cchFilePath) LPSTR, _In_ DWORD, _In_ DWORD );
_GetFinalPathNameByHandleA Win_GetFinalPathNameByHandleA;
const char *Sys_RealPath( const char *path )
{
	static char realPath[MAX_PATH];
	HANDLE fileHandle;
	DWORD len;

	// Return the original path if the system doesn't support GetFinalPathNameByHandleA
	if ( !Win_GetFinalPathNameByHandleA ) return path;

	// Get a handle to later resolve symlinks
	fileHandle = CreateFileA( (LPCSTR)path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );

	// If we can't access it return the original instead
	if( fileHandle == INVALID_HANDLE_VALUE )
		return path;

	// Get the resolvedName from the handle
	len = Win_GetFinalPathNameByHandleA( fileHandle, (LPSTR)realPath, sizeof(realPath), VOLUME_NAME_NT );

	// Close the handle
	CloseHandle( fileHandle );

	// If it's longer than we can store return "" to disable access
	if( len >= sizeof(realPath) )
		return "";

	return realPath;
}

/*
===============
Sys_FindFunctions
===============
*/
int Sys_FindFunctions( void )
{
	int missingFuncs = 0;

	// Get the kernel32 handle and try to find the function "GetFinalPathNameByHandleA"
	HINSTANCE handle = GetModuleHandleA( "KERNEL32" );
	if ( handle ) Win_GetFinalPathNameByHandleA = (_GetFinalPathNameByHandleA)GetProcAddress( handle, "GetFinalPathNameByHandleA" );
	if ( !Win_GetFinalPathNameByHandleA ) missingFuncs++;

	return missingFuncs;
}

