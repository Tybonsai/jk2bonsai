// https_win.cpp -- HTTPS requests and checked downloads with WinHTTP (see https_win.h)
//
// WinHTTP verifies the server's certificate and follows redirects, never from https to plain http.
// The requests carry nothing about the player: the program's name and version as the User-Agent.

#ifdef _WIN32

#include "https_win.h"
#include <mv_setup.h>

#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define HTTPS_LEN( a )	( sizeof( a ) / sizeof( ( a )[0] ) )

/*
==================
HTTPS_Open

A GET of url, answered 200.
==================
*/
bool HTTPS_Open( const char *url, const wchar_t *headers, HINTERNET handles[3], bool allowLocal ) {
	wchar_t			wurl[2048], host[256], path[2048], agent[64];
	URL_COMPONENTS	uc;
	DWORD			status = 0, statusSize = sizeof( status );
	bool			secure;

	handles[0] = handles[1] = handles[2] = NULL;
	if ( !MultiByteToWideChar( CP_UTF8, 0, url, -1, wurl, (int)HTTPS_LEN( wurl ) ) ) {
		return false;
	}
	memset( &uc, 0, sizeof( uc ) );
	uc.dwStructSize = sizeof( uc );
	uc.lpszHostName = host;
	uc.dwHostNameLength = (DWORD)HTTPS_LEN( host );
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = (DWORD)HTTPS_LEN( path );
	if ( !WinHttpCrackUrl( wurl, 0, 0, &uc ) ) {
		return false;
	}
	secure = ( uc.nScheme == INTERNET_SCHEME_HTTPS );
	if ( !secure && !( allowLocal && uc.nScheme == INTERNET_SCHEME_HTTP && !wcscmp( host, L"127.0.0.1" ) ) ) {
		return false;
	}
	swprintf( agent, HTTPS_LEN( agent ), L"jk2bonsai/%hs", BONSAI_VERSION );

	handles[0] = WinHttpOpen( agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 );
	if ( !handles[0] ) {
		return false;
	}
	WinHttpSetTimeouts( handles[0], HTTPS_TIMEOUT_MS, HTTPS_TIMEOUT_MS, HTTPS_TIMEOUT_MS, HTTPS_TIMEOUT_MS );
	handles[1] = WinHttpConnect( handles[0], host, uc.nPort, 0 );
	if ( !handles[1] ) {
		return false;
	}
	// (a release download is redirected to GitHub's file host; WinHTTP follows it, never to plain http)
	handles[2] = WinHttpOpenRequest( handles[1], L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		secure ? WINHTTP_FLAG_SECURE : 0 );
	if ( !handles[2] ) {
		return false;
	}
	if ( !WinHttpSendRequest( handles[2], headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
			WINHTTP_NO_REQUEST_DATA, 0, 0, 0 )
		|| !WinHttpReceiveResponse( handles[2], NULL ) ) {
		return false;
	}
	return WinHttpQueryHeaders( handles[2], WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
		WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX ) && status == 200;
}

/*
==================
HTTPS_Send

A request of any method with a body, and its answer whatever its status.
==================
*/
bool HTTPS_Send( const char *method, const char *url, const wchar_t *headers, const void *body, size_t bodyLength,
	std::string &answer, int &status, size_t maxAnswer, int timeoutMs, bool allowLocal ) {
	wchar_t			wurl[2048], host[256], path[2048], agent[64], wmethod[16];
	URL_COMPONENTS	uc;
	HINTERNET		h[3] = { NULL, NULL, NULL };
	DWORD			code = 0, codeSize = sizeof( code ), got = 0;
	bool			secure, ok = false;
	char			chunk[8192];

	answer.clear();
	status = 0;
	if ( !MultiByteToWideChar( CP_UTF8, 0, url, -1, wurl, (int)HTTPS_LEN( wurl ) )
		|| !MultiByteToWideChar( CP_UTF8, 0, method, -1, wmethod, (int)HTTPS_LEN( wmethod ) ) ) {
		return false;
	}
	memset( &uc, 0, sizeof( uc ) );
	uc.dwStructSize = sizeof( uc );
	uc.lpszHostName = host;
	uc.dwHostNameLength = (DWORD)HTTPS_LEN( host );
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = (DWORD)HTTPS_LEN( path );
	uc.dwExtraInfoLength = 0;
	if ( !WinHttpCrackUrl( wurl, 0, 0, &uc ) ) {
		return false;
	}
	secure = ( uc.nScheme == INTERNET_SCHEME_HTTPS );
	if ( !secure && !( allowLocal && uc.nScheme == INTERNET_SCHEME_HTTP && !wcscmp( host, L"127.0.0.1" ) ) ) {
		return false;
	}
	if ( !timeoutMs ) {
		timeoutMs = HTTPS_TIMEOUT_MS;
	}
	swprintf( agent, HTTPS_LEN( agent ), L"jk2bonsai/%hs", BONSAI_VERSION );
	h[0] = WinHttpOpen( agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 );
	if ( h[0] ) {
		WinHttpSetTimeouts( h[0], HTTPS_TIMEOUT_MS, HTTPS_TIMEOUT_MS, timeoutMs, timeoutMs );
		h[1] = WinHttpConnect( h[0], host, uc.nPort, 0 );
	}
	if ( h[1] ) {
		h[2] = WinHttpOpenRequest( h[1], wmethod, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
			secure ? WINHTTP_FLAG_SECURE : 0 );
	}
	if ( h[2] && WinHttpSendRequest( h[2], headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
			body && bodyLength ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA, (DWORD)( body ? bodyLength : 0 ),
			(DWORD)( body ? bodyLength : 0 ), 0 )
		&& WinHttpReceiveResponse( h[2], NULL )
		&& WinHttpQueryHeaders( h[2], WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
			&code, &codeSize, WINHTTP_NO_HEADER_INDEX ) ) {
		ok = true;
		status = (int)code;
		while ( answer.size() < maxAnswer && WinHttpReadData( h[2], chunk, sizeof( chunk ), &got ) && got > 0 ) {
			answer.append( chunk, got < maxAnswer - answer.size() ? got : maxAnswer - answer.size() );
		}
	}
	HTTPS_Close( h );
	return ok;
}

void HTTPS_Close( HINTERNET handles[3] ) {
	for ( int i = 2; i >= 0; i-- ) {
		if ( handles[i] ) {
			WinHttpCloseHandle( handles[i] );
			handles[i] = NULL;
		}
	}
}

static void HTTPS_Hex( const unsigned char digest[32], char hex[65] ) {
	static const char digits[] = "0123456789abcdef";

	for ( int i = 0; i < 32; i++ ) {
		hex[i * 2] = digits[digest[i] >> 4];
		hex[i * 2 + 1] = digits[digest[i] & 15];
	}
	hex[64] = '\0';
}

/*
==================
HTTPS_Download

Saves url to path while hashing it, and keeps it only when its SHA-256 is the one expected.
==================
*/
httpsResult_t HTTPS_Download( const char *url, const wchar_t *path, const char *sha256, long long maxBytes,
	httpsProgress_t progress, void *context, const std::atomic<bool> *cancel, bool allowLocal ) {
	static const int	chunkSize = 65536;
	char				*chunk = NULL;
	HINTERNET			h[3];
	BCRYPT_ALG_HANDLE	alg = NULL;
	BCRYPT_HASH_HANDLE	hash = NULL;
	unsigned char		digest[32];
	char				hex[65], expected[65];
	wchar_t				lengthText[32];
	DWORD				lengthSize = sizeof( lengthText ), got;
	long long			total = 0, length = 0;
	FILE				*f = NULL;
	httpsResult_t		result = HTTPS_OK;
	int					i;

	for ( i = 0; i < 64 && sha256[i]; i++ ) {
		char c = sha256[i];
		expected[i] = ( c >= 'A' && c <= 'F' ) ? (char)( c - 'A' + 'a' ) : c;
	}
	expected[i] = '\0';

	if ( !HTTPS_Open( url, NULL, h, allowLocal ) ) {
		result = HTTPS_UNREACHABLE;
		goto done;
	}
	if ( WinHttpQueryHeaders( h[2], WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &lengthSize, WINHTTP_NO_HEADER_INDEX ) ) {
		length = _wtoi64( lengthText );
	}
	if ( length > maxBytes ) {
		result = HTTPS_TOO_BIG;
		goto done;
	}
	if ( BCryptOpenAlgorithmProvider( &alg, BCRYPT_SHA256_ALGORITHM, NULL, 0 ) < 0
		|| BCryptCreateHash( alg, &hash, NULL, 0, NULL, 0, 0 ) < 0 ) {
		result = HTTPS_NO_SHA256;
		goto done;
	}
	chunk = (char *)malloc( chunkSize );
	f = chunk ? _wfopen( path, L"wb" ) : NULL;
	if ( !f ) {
		result = HTTPS_SAVE_FAILED;
		goto done;
	}
	if ( progress ) {
		progress( 0, length, context );
	}
	while ( WinHttpReadData( h[2], chunk, chunkSize, &got ) && got > 0 ) {
		if ( cancel && *cancel ) {
			result = HTTPS_CANCELLED;
			goto done;
		}
		total += got;
		if ( total > maxBytes ) {
			result = HTTPS_TOO_BIG;
			goto done;
		}
		if ( fwrite( chunk, 1, got, f ) != got || BCryptHashData( hash, (PUCHAR)chunk, got, 0 ) < 0 ) {
			result = HTTPS_SAVE_FAILED;
			goto done;
		}
		if ( progress ) {
			progress( total, length, context );
		}
	}
	if ( fclose( f ) ) {
		f = NULL;
		result = HTTPS_SAVE_FAILED;
		goto done;
	}
	f = NULL;
	if ( total == 0 || ( length > 0 && total != length ) ) {
		result = HTTPS_CUT_OFF;
		goto done;
	}
	if ( BCryptFinishHash( hash, digest, sizeof( digest ), 0 ) < 0 ) {
		result = HTTPS_NO_SHA256;
		goto done;
	}
	HTTPS_Hex( digest, hex );
	if ( strcmp( hex, expected ) ) {
		result = HTTPS_WRONG_SHA256;
	}

done:
	if ( f ) fclose( f );
	if ( hash ) BCryptDestroyHash( hash );
	if ( alg ) BCryptCloseAlgorithmProvider( alg, 0 );
	free( chunk );
	HTTPS_Close( h );
	if ( result != HTTPS_OK ) {
		DeleteFileW( path );
	}
	return result;
}

/*
==================
HTTPS_FileSha256
==================
*/
bool HTTPS_FileSha256( const wchar_t *path, char hex[65] ) {
	static const int	chunkSize = 1 << 20;
	BCRYPT_ALG_HANDLE	alg = NULL;
	BCRYPT_HASH_HANDLE	hash = NULL;
	unsigned char		digest[32];
	char				*chunk = (char *)malloc( chunkSize );
	FILE				*f = chunk ? _wfopen( path, L"rb" ) : NULL;
	size_t				got;
	bool				ok = false;

	if ( f && BCryptOpenAlgorithmProvider( &alg, BCRYPT_SHA256_ALGORITHM, NULL, 0 ) >= 0
		&& BCryptCreateHash( alg, &hash, NULL, 0, NULL, 0, 0 ) >= 0 ) {
		ok = true;
		while ( ok && ( got = fread( chunk, 1, chunkSize, f ) ) > 0 ) {
			ok = BCryptHashData( hash, (PUCHAR)chunk, (ULONG)got, 0 ) >= 0;
		}
		ok = ok && !ferror( f ) && BCryptFinishHash( hash, digest, sizeof( digest ), 0 ) >= 0;
		if ( ok ) {
			HTTPS_Hex( digest, hex );
		}
	}
	if ( f ) fclose( f );
	if ( hash ) BCryptDestroyHash( hash );
	if ( alg ) BCryptCloseAlgorithmProvider( alg, 0 );
	free( chunk );
	return ok;
}

bool HTTPS_Sha256( const void *data, size_t length, char hex[65] ) {
	BCRYPT_ALG_HANDLE	alg = NULL;
	BCRYPT_HASH_HANDLE	hash = NULL;
	unsigned char		digest[32];
	bool				ok;

	ok = BCryptOpenAlgorithmProvider( &alg, BCRYPT_SHA256_ALGORITHM, NULL, 0 ) >= 0
		&& BCryptCreateHash( alg, &hash, NULL, 0, NULL, 0, 0 ) >= 0
		&& BCryptHashData( hash, (PUCHAR)data, (ULONG)length, 0 ) >= 0
		&& BCryptFinishHash( hash, digest, sizeof( digest ), 0 ) >= 0;
	if ( ok ) {
		HTTPS_Hex( digest, hex );
	}
	if ( hash ) BCryptDestroyHash( hash );
	if ( alg ) BCryptCloseAlgorithmProvider( alg, 0 );
	return ok;
}

bool HTTPS_Random( unsigned char *out, size_t length ) {
	return BCryptGenRandom( NULL, out, (ULONG)length, BCRYPT_USE_SYSTEM_PREFERRED_RNG ) >= 0;
}

const char *HTTPS_ResultText( httpsResult_t result ) {
	switch ( result ) {
	case HTTPS_OK:				return "downloaded";
	case HTTPS_UNREACHABLE:		return "the server could not be reached";
	case HTTPS_NO_SHA256:		return "this system has no SHA-256";
	case HTTPS_SAVE_FAILED:		return "the download could not be saved";
	case HTTPS_TOO_BIG:			return "the download is larger than it should be";
	case HTTPS_CANCELLED:		return "cancelled";
	case HTTPS_CUT_OFF:			return "the download was cut off";
	case HTTPS_WRONG_SHA256:	return "the download is not the file expected (its SHA-256 differs)";
	}
	return "the download failed";
}

#endif // _WIN32
