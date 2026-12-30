#include "stdafx.h"

#include "DarkMode.h"
#include "Utility.h"
#include "VUPlayer.h"

#include <fstream>
#include <sstream>

#define MAX_LOADSTRING 100

using namespace Gdiplus;

// Global Variables
HINSTANCE g_hInst = 0;
HWND g_hWnd = 0;
WCHAR g_szTitle[ MAX_LOADSTRING ] = {};
WCHAR g_szWindowClass[ MAX_LOADSTRING ] = {};
UINT g_MsgTaskbarButtonCreated = 0;

// Forward declarations of functions included in this code module:
ATOM MyRegisterClass( HINSTANCE hInstance );
BOOL InitInstance( HINSTANCE, int );
LRESULT CALLBACK WndProc( HWND, UINT, WPARAM, LPARAM );
INT_PTR CALLBACK About( HWND, UINT, WPARAM, LPARAM );

// ID with which to tag WM_COPYDATA messages when passing filenames to the application via the command line.
// Copied data should be an array of null terminated WCHAR strings, ending with an additional null terminator.
static const UINT VUPLAYER_COPYDATA = 0x1974;

// Command line switch to run in 'portable' mode (i.e. use the application folder for database storage).
static const TCHAR s_portableCmdLineSwitch[] = L"-portable";

// Command line switch to set the database access mode.
static const TCHAR s_databasemodeCmdLineSwitch[] = L"-mode";

// Makes a basic check to see whether a command line entry represents Audio CD autoplay.
// Returns the Audio CD path to autoplay, or an empty string otherwise.
std::wstring AutoplayAudioCD( LPCWSTR cmdLineEntry )
{
	std::wstring autoplay;
	if ( nullptr != cmdLineEntry ) {
		std::wstring str( cmdLineEntry );
		if ( ( str.size() >= 2 ) && ( str.size() <= 3 ) ) {
			str = str.substr( 0, 2 );
			str += L"\\";
			const UINT driveType = GetDriveType( str.c_str() );
			if ( ( DRIVE_CDROM == driveType ) && CDDAMedia::ContainsCDAudio( str[ 0 ] ) ) {
				autoplay = str;
			}
		}
	}
	return autoplay;
}

// Entry point
int APIENTRY wWinMain( _In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPWSTR lpCmdLine, _In_ int nCmdShow )
{
	UNREFERENCED_PARAMETER( hPrevInstance );
	UNREFERENCED_PARAMETER( lpCmdLine );

	// Initialize global strings
	LoadStringW( hInstance, IDS_APP_TITLE, g_szTitle, MAX_LOADSTRING );
	LoadStringW( hInstance, IDC_VUPLAYER, g_szWindowClass, MAX_LOADSTRING );

	// Parse command line
	std::list<std::wstring> cmdLineFiles;
	bool portable = false;
	Database::Mode mode = Database::Mode::Disk;

	int numArgs = 0;
	LPWSTR* args = CommandLineToArgvW( GetCommandLine(), &numArgs );
	if ( nullptr != args ) {
		for ( int argc = 1; argc < numArgs; argc++ ) {
			if ( 0 == _wcsicmp( args[ argc ], s_portableCmdLineSwitch ) ) {
				// Portable mode.
				portable = true;
			} else if ( 0 == _wcsicmp( args[ argc ], s_databasemodeCmdLineSwitch ) ) {
				// Handle the '-mode' command-line switch (and the following database access mode argument).
				if ( ( argc + 1 ) < numArgs ) {
					try {
						const int value = std::stoi( args[ argc + 1 ] );
						if ( ( value >= static_cast<int>( Database::Mode::Disk ) ) && ( value <= static_cast<int>( Database::Mode::Memory ) ) ) {
							mode = static_cast<Database::Mode>( value );
							++argc;
						}
					} catch ( const std::logic_error& ) {
					}
				}
			} else {
				const DWORD attributes = GetFileAttributes( args[ argc ] );
				if ( ( INVALID_FILE_ATTRIBUTES != attributes ) && !( FILE_ATTRIBUTE_DIRECTORY & attributes ) ) {
					cmdLineFiles.push_back( args[ argc ] );
				} else if ( cmdLineFiles.empty() ) {
					const std::wstring autoplay = AutoplayAudioCD( args[ argc ] );
					if ( !autoplay.empty() ) {
						cmdLineFiles.push_back( autoplay );
						break;
					} else if ( FILE_ATTRIBUTE_DIRECTORY & attributes ) {
						cmdLineFiles.push_back( args[ argc ] );
						break;
					}
				}
			}
		}
		LocalFree( args );
	}

	// Limit application to a single instance.
	// When several instances are launched in quick succession (e.g. opening a file while the application is still starting), the first instance might not yet have
	// created its main window, or be ready to accept command line files, so keep retrying for a short while rather than discarding the files.
	COPYDATASTRUCT copyData = {};
	std::vector<WCHAR> copyBuffer;
	if ( !cmdLineFiles.empty() ) {
		copyData.dwData = VUPLAYER_COPYDATA;
		for ( const auto& filename : cmdLineFiles ) {
			copyData.cbData += static_cast<DWORD>( 1 + filename.size() );
		}
		copyData.cbData += 1;
		copyBuffer.resize( copyData.cbData, 0 );
		copyData.cbData *= sizeof( WCHAR );
		copyData.lpData = copyBuffer.data();
		WCHAR* destFilename = copyBuffer.data();
		for ( const auto& srcFilename : cmdLineFiles ) {
			wcscpy_s( destFilename, 1 + srcFilename.size(), srcFilename.c_str() );
			destFilename += ( 1 + srcFilename.size() );
		}
	}

	constexpr ULONGLONG kExistingInstanceTimeout = 5000;
	constexpr DWORD kExistingInstanceRetryInterval = 100;
	constexpr UINT kCopyDataTimeout = 5000;
	const ULONGLONG startTime = GetTickCount64();
	bool existingActivated = false;
	bool filesHandled = cmdLineFiles.empty();
	HANDLE hMutex = NULL;
	while ( true ) {
		hMutex = CreateMutex( NULL /*attributes*/, FALSE /*initialOwner*/, g_szWindowClass );
		if ( ( NULL == hMutex ) || ( ERROR_ALREADY_EXISTS != GetLastError() ) ) {
			// This is the only instance (the mutex handle is kept open until the application exits).
			break;
		}
		CloseHandle( hMutex );
		hMutex = NULL;

		if ( const HWND existingWnd = FindWindow( g_szWindowClass, NULL /*windowName*/ ); NULL != existingWnd ) {
			if ( !existingActivated ) {
				if ( IsIconic( existingWnd ) ) {
					ShowWindow( existingWnd, SW_RESTORE );
				}
				SetForegroundWindow( existingWnd );
				existingActivated = true;
			}

			if ( !filesHandled ) {
				// The existing instance returns TRUE once it has accepted the files, and FALSE if it is still initialising.
				DWORD_PTR result = FALSE;
				if ( 0 == SendMessageTimeout( existingWnd, WM_COPYDATA, 0 /*wParam*/, reinterpret_cast<LPARAM>( &copyData ), SMTO_ABORTIFHUNG, kCopyDataTimeout, &result ) ) {
					// The existing instance is not responding, so don't retry (it might yet process the message, and receive the files twice).
					filesHandled = true;
				} else if ( TRUE == result ) {
					filesHandled = true;
				}
			}
		}

		if ( ( existingActivated && filesHandled ) || ( ( GetTickCount64() - startTime ) >= kExistingInstanceTimeout ) ) {
			return FALSE;
		}
		Sleep( kExistingInstanceRetryInterval );
	}

	// Initialise dark mode support (this must happen before any windows are created).
	DarkMode::Initialise();

	// Perform application initialization
	MyRegisterClass( hInstance );
	if ( !InitInstance( hInstance, nCmdShow ) ) {
		return FALSE;
	}

	CoInitializeEx( NULL /*reserved*/, COINIT_APARTMENTTHREADED );
	INITCOMMONCONTROLSEX initCC = {};
	initCC.dwSize = sizeof( INITCOMMONCONTROLSEX );
	initCC.dwICC = ICC_WIN95_CLASSES | ICC_COOL_CLASSES;
	InitCommonControlsEx( &initCC );

	GdiplusStartupInput gdiplusStartupInput;
	ULONG_PTR gdiplusToken;
	GdiplusStartup( &gdiplusToken, &gdiplusStartupInput, NULL );

	SetErrorMode( SEM_FAILCRITICALERRORS );

	VUPlayer* vuplayer = new VUPlayer( g_hInst, g_hWnd, cmdLineFiles, portable, mode );

	SetWindowLongPtr( g_hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>( vuplayer ) );
	MSG msg;
	// Main message loop
	while ( GetMessage( &msg, nullptr, 0, 0 ) ) {
		if ( !TranslateAccelerator( g_hWnd, vuplayer->GetAcceleratorTable(), &msg ) && !IsDialogMessage( g_hWnd, &msg ) && !IsDialogMessage( vuplayer->GetEQ(), &msg ) ) {
			TranslateMessage( &msg );
			DispatchMessage( &msg );
		}
	}

	delete vuplayer;

	GdiplusShutdown( gdiplusToken );

	sqlite3_shutdown();
	CoUninitialize();

	CloseHandle( hMutex );

	return (int)msg.wParam;
}

//Registers the window class
ATOM MyRegisterClass( HINSTANCE hInstance )
{
	WNDCLASSEXW wcex = {};

	wcex.cbSize = sizeof( WNDCLASSEX );

	wcex.style = CS_HREDRAW | CS_VREDRAW;
	wcex.lpfnWndProc = WndProc;
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = hInstance;
	wcex.hIcon = LoadIcon( hInstance, MAKEINTRESOURCE( IDI_VUPLAYER ) );
	wcex.hCursor = LoadCursor( nullptr, IDC_ARROW );
	wcex.lpszMenuName = MAKEINTRESOURCEW( IDC_VUPLAYER );
	wcex.lpszClassName = g_szWindowClass;

	LoadIconMetric( hInstance, MAKEINTRESOURCE( IDI_VUPLAYER ), LIM_SMALL, &wcex.hIconSm );

	return RegisterClassExW( &wcex );
}

// Saves instance handle and creates main window
BOOL InitInstance( HINSTANCE hInstance, int /*nCmdShow*/ )
{
	g_hInst = hInstance;

	if ( IsWindows10() ) {
		// Register the appropriate Windows message, so that we can use taskbar extension shell methods.
		g_MsgTaskbarButtonCreated = RegisterWindowMessage( L"TaskbarButtonCreated" );
	}

	const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS;
	const int width = static_cast<int>( 1024 * GetDPIScaling() );
	const int height = static_cast<int>( 640 * GetDPIScaling() );

	// Centre on the primary monitor work area (any saved window position is applied later).
	int x = 0;
	int y = 0;
	MONITORINFO monitorInfo = {};
	monitorInfo.cbSize = sizeof( MONITORINFO );
	if ( GetMonitorInfo( MonitorFromPoint( {}, MONITOR_DEFAULTTOPRIMARY ), &monitorInfo ) ) {
		const RECT& workArea = monitorInfo.rcWork;
		x = std::max( workArea.left, workArea.left + ( workArea.right - workArea.left - width ) / 2 );
		y = std::max( workArea.top, workArea.top + ( workArea.bottom - workArea.top - height ) / 2 );
	}
	g_hWnd = CreateWindowW( g_szWindowClass, g_szTitle, style, x, y, width, height, nullptr, nullptr, hInstance, nullptr );
	const BOOL success = ( NULL != g_hWnd );
	if ( success ) {
		DarkMode::ApplyToMainWindow( g_hWnd );
	}

	return success;
}

// Message handler for main window
LRESULT CALLBACK WndProc( HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam )
{
	if ( LRESULT darkModeResult = 0; DarkMode::HandleMainWindowMessage( hWnd, message, wParam, lParam, darkModeResult ) ) {
		return darkModeResult;
	}

	VUPlayer* vuplayer = reinterpret_cast<VUPlayer*>( GetWindowLongPtr( hWnd, GWLP_USERDATA ) );
	switch ( message )
	{
		case WM_COMMAND: {
			const int wmId = LOWORD( wParam );
			// Parse the menu selections:
			switch ( wmId ) {
				case IDM_ABOUT: {
					const HWND previousFocus = GetFocus();
					DialogBoxParam( g_hInst, MAKEINTRESOURCE( IDD_ABOUTBOX ), hWnd, About, reinterpret_cast<LPARAM>( vuplayer ) );
					SetFocus( previousFocus );
					break;
				}
				case IDM_EXIT: {
					DestroyWindow( hWnd );
					break;
				}
				default: {
					if ( nullptr != vuplayer ) {
						vuplayer->OnCommand( wmId );
					}
					break;
				}
			}
			break;
		}
		case WM_ERASEBKGND: {
			return TRUE;
		}
		case WM_PAINT: {
			PAINTSTRUCT ps = {};
			BeginPaint( hWnd, &ps );
			if ( nullptr != vuplayer ) {
				vuplayer->OnPaint( ps );
			} else {
				FillRect( ps.hdc, &ps.rcPaint, DarkMode::GetWindowBackgroundBrush() );
			}
			EndPaint( hWnd, &ps );
			break;
		}
		case WM_DESTROY: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnDestroy();
			}
			SetWindowLongPtr( hWnd, DWLP_USER, 0 );
			PostQuitMessage( 0 );
			break;
		}
		case WM_SIZE: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnSize( wParam, lParam );
			}
			break;
		}
		case WM_NOTIFY: {
			if ( nullptr != vuplayer ) {
				LRESULT result = 0;
				if ( vuplayer->OnNotify( wParam, lParam, result ) ) {
					return result;
				}
			}
			break;
		}
		case WM_TIMER: {
			if ( ( nullptr != vuplayer ) && vuplayer->OnTimer( wParam ) ) {
				return 0;
			}
			break;
		}
		case WM_GETMINMAXINFO: {
			if ( nullptr != vuplayer ) {
				LPMINMAXINFO minMaxInfo = reinterpret_cast<LPMINMAXINFO>( lParam );
				vuplayer->OnMinMaxInfo( minMaxInfo );
			}
			break;
		}
		case WM_INITMENU: {
			if ( nullptr != vuplayer ) {
				const HMENU menu = reinterpret_cast<HMENU>( wParam );
				vuplayer->OnInitMenu( menu );
			}
			break;
		}
		case WM_INITMENUPOPUP: {
			if ( nullptr != vuplayer ) {
				const HMENU menu = reinterpret_cast<HMENU>( wParam );
				vuplayer->OnInitMenuPopup( menu );
			}
			break;
		}
		case WM_HOTKEY: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnHotkey( wParam );
			}
			break;
		}
		case WM_DEVICECHANGE: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnDeviceChange( wParam, lParam );
			}
			break;
		}
		case WM_SYSCOLORCHANGE: {
			// The high contrast state might have changed, which affects whether dark mode is active.
			if ( DarkMode::Refresh() ) {
				if ( nullptr != vuplayer ) {
					vuplayer->OnDarkModeChange();
				} else {
					DarkMode::ApplyToMainWindow( hWnd );
				}
			} else if ( nullptr != vuplayer ) {
				vuplayer->OnSysColorChange();
			}
			break;
		}
		case WM_SETTINGCHANGE: {
			// Handle changes to the Windows app colour scheme.
			if ( DarkMode::IsColourSchemeChange( lParam ) ) {
				if ( DarkMode::Refresh() ) {
					if ( nullptr != vuplayer ) {
						vuplayer->OnDarkModeChange();
					} else {
						DarkMode::ApplyToMainWindow( hWnd );
					}
				} else if ( nullptr != vuplayer ) {
					vuplayer->OnColourModeChange();
				}
			}
			break;
		}
		case WM_QUERYENDSESSION: {
			// Allow the session to end (or the application to be closed by the Restart Manager).
			return TRUE;
		}
		case WM_ENDSESSION: {
			// When the session is ending, the process is terminated once this message has been handled, without the window being destroyed.
			// So destroy the window now, which saves the settings, playlists & play count in the same way as when the application is closed.
			if ( FALSE != wParam ) {
				DestroyWindow( hWnd );
			}
			return 0;
		}
		case WM_POWERBROADCAST: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnPowerBroadcast( wParam );
			}
			return TRUE;
		}
		case WM_DISPLAYCHANGE: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnDisplayChange();
			}
			break;
		}
		case WM_COPYDATA: {
			if ( nullptr != vuplayer ) {
				COPYDATASTRUCT* copyData = reinterpret_cast<COPYDATASTRUCT*>( lParam );
				if ( ( nullptr != copyData ) && ( VUPLAYER_COPYDATA == copyData->dwData ) && ( 0 != copyData->cbData ) && ( nullptr != copyData->lpData ) ) {
					// Ensure that the string array ends with a double null-terminator.
					const WCHAR* srcBuffer = reinterpret_cast<WCHAR*>( copyData->lpData );
					const int srcBufferSize = copyData->cbData / sizeof( WCHAR );
					std::vector<WCHAR> destBuffer( 2 + srcBufferSize, 0 );
					wmemcpy_s( destBuffer.data(), srcBufferSize, srcBuffer, srcBufferSize );
					std::list<std::wstring> filenames;
					WCHAR* filename = destBuffer.data();
					while ( 0 != *filename ) {
						const DWORD attributes = GetFileAttributes( filename );
						if ( ( INVALID_FILE_ATTRIBUTES != attributes ) && !( FILE_ATTRIBUTE_DIRECTORY & attributes ) ) {
							filenames.push_back( filename );
						} else if ( filenames.empty() ) {
							const std::wstring autoplay = AutoplayAudioCD( filename );
							if ( !autoplay.empty() ) {
								filenames.push_back( autoplay );
								break;
							} else if ( FILE_ATTRIBUTE_DIRECTORY & attributes ) {
								filenames.push_back( filename );
								break;
							}
						}
						filename += ( 1 + wcslen( filename ) );
					}
					vuplayer->OnCommandLineFiles( filenames );
					// Let the sending instance know that the files have been accepted.
					return TRUE;
				}
			}
			break;
		}
		case MSG_RESTARTPLAYBACK: {
			if ( nullptr != vuplayer ) {
				const long itemID = static_cast<long>( wParam );
				vuplayer->OnRestartPlayback( itemID );
			}
			break;
		}
		case MSG_MEDIAUPDATED: {
			if ( nullptr != vuplayer ) {
				const MediaInfo* previousMediaInfo = reinterpret_cast<const MediaInfo*>( wParam );
				const MediaInfo* updatedMediaInfo = reinterpret_cast<const MediaInfo*>( lParam );
				vuplayer->OnHandleMediaUpdate( previousMediaInfo, updatedMediaInfo );
				delete previousMediaInfo;
				previousMediaInfo = nullptr;
				delete updatedMediaInfo;
				updatedMediaInfo = nullptr;
			}
			break;
		}
		case MSG_LIBRARYREFRESHED: {
			if ( nullptr != vuplayer ) {
				const MediaInfo::List* removedFiles = reinterpret_cast<const MediaInfo::List*>( wParam );
				vuplayer->OnHandleLibraryRefreshed( removedFiles );
				delete removedFiles;
				removedFiles = nullptr;
			}
			break;
		}
		case MSG_MEDIACONTROLBUTTON: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnMediaControlButton( static_cast<MediaControls::Button>( wParam ) );
			}
			break;
		}
		case MSG_DISCREFRESHED: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnHandleDiscRefreshed();
			}
			break;
		}
		case MSG_MUSICBRAINZQUERYRESULT: {
			if ( nullptr != vuplayer ) {
				const MusicBrainz::Result* result = reinterpret_cast<const MusicBrainz::Result*>( wParam );
				if ( nullptr != result ) {
					vuplayer->OnMusicBrainzResult( *result, lParam );
					delete result;
					result = nullptr;
				}
			}
			break;
		}
		case MSG_TRAYNOTIFY: {
			if ( nullptr != vuplayer ) {
				vuplayer->OnTrayNotify( wParam, lParam );
			}
			break;
		}
		default: {
			if ( ( g_MsgTaskbarButtonCreated == message ) && ( 0 != g_MsgTaskbarButtonCreated ) && ( nullptr != vuplayer ) ) {
				vuplayer->OnTaskbarButtonCreated();
			}
			break;
		}
	}
	return DefWindowProc( hWnd, message, wParam, lParam );
}

// Message handler for about box
INT_PTR CALLBACK About( HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam )
{
	UNREFERENCED_PARAMETER( lParam );
	switch ( message ) {
		case WM_INITDIALOG: {
			CentreDialog( hDlg );
			VUPlayer* vuplayer = reinterpret_cast<VUPlayer*>( lParam );
			if ( nullptr != vuplayer ) {
				const std::wstring bassVersion = vuplayer->GetBassVersion();
				SetDlgItemText( hDlg, IDC_ABOUT_BASSVERSION, bassVersion.c_str() );
			}
			DarkMode::ApplyToDialog( hDlg );
			LayoutDialogTextControls( hDlg );
			return (INT_PTR)TRUE;
		}
		case WM_NOTIFY: {
			PNMLINK nmlink = reinterpret_cast<PNMLINK>( lParam );
			if ( nullptr != nmlink ) {
				if ( NM_CLICK == nmlink->hdr.code ) {
					switch ( nmlink->hdr.idFrom ) {
						case IDC_SYSLINK_VUPLAYER: {
							ShellExecute( NULL, L"open", L"http://www.vuplayer.com", NULL, NULL, SW_SHOWNORMAL );
							break;
						}
						case IDC_SYSLINK_BASS: {
							ShellExecute( NULL, L"open", L"http://www.un4seen.com", NULL, NULL, SW_SHOWNORMAL );
							break;
						}
						case IDC_SYSLINK_MUSICBRAINZ: {
							ShellExecute( NULL, L"open", L"https://musicbrainz.org/", NULL, NULL, SW_SHOWNORMAL );
							break;
						}
						default: {
							break;
						}
					}
				}
			}
			break;
		}
		case WM_COMMAND: {
			if ( LOWORD( wParam ) == IDOK || LOWORD( wParam ) == IDCANCEL ) {
				EndDialog( hDlg, LOWORD( wParam ) );
				return (INT_PTR)TRUE;
			}
			break;
		}
	}
	return (INT_PTR)FALSE;
}
