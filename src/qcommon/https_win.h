// https_win.h -- HTTPS requests and checked downloads with WinHTTP (Windows only)
//
// Shared by the client's release check and updater (client/cl_update.cpp) and the AI Padawan
// trainer helper (trainer/trainer_main.cpp), which links it without the engine: nothing here calls
// the engine, so it runs on any thread.

#ifndef HTTPS_WIN_H
#define HTTPS_WIN_H

#ifdef _WIN32

#include <windows.h>
#include <winhttp.h>
#include <atomic>

#define HTTPS_TIMEOUT_MS	5000		// each of resolve, connect, send, receive

// what went wrong in HTTPS_Download (the callers say it in their own words)
typedef enum {
	HTTPS_OK,
	HTTPS_UNREACHABLE,		// no answer, or not 200
	HTTPS_NO_SHA256,		// the system has no SHA-256
	HTTPS_SAVE_FAILED,		// the file could not be written
	HTTPS_TOO_BIG,			// more than maxBytes
	HTTPS_CANCELLED,
	HTTPS_CUT_OFF,			// fewer bytes than the server said
	HTTPS_WRONG_SHA256		// the file is not the one expected
} httpsResult_t;

// progress: bytes so far, and the whole (0 when the server did not say); called on the download's thread
typedef void ( *httpsProgress_t )( long long done, long long length, void *context );

// handles[0] the session, [1] the connection, [2] the request. url must be https, or, with allowLocal
// (tests), http://127.0.0.1. True when it was answered 200; close the handles with HTTPS_Close
// either way.
bool HTTPS_Open( const char *url, const wchar_t *headers, HINTERNET handles[3], bool allowLocal = false );
void HTTPS_Close( HINTERNET handles[3] );

// A GET of url saved to path while it is hashed. The file is kept only when its SHA-256 is sha256
// (64 hex digits, either case); otherwise it is deleted. cancel (may be NULL) is checked between
// chunks; progress (may be NULL) is called after each.
httpsResult_t HTTPS_Download( const char *url, const wchar_t *path, const char *sha256, long long maxBytes,
	httpsProgress_t progress, void *context, const std::atomic<bool> *cancel, bool allowLocal = false );

// the SHA-256 of a file, as 64 lower-case hex digits and a terminator; false when it cannot be read
bool HTTPS_FileSha256( const wchar_t *path, char hex[65] );

// a plain description of a result, for messages
const char *HTTPS_ResultText( httpsResult_t result );

#endif // _WIN32

#endif // HTTPS_WIN_H
