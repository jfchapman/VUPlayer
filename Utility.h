#pragma once

#include "stdafx.h"

#include <algorithm>
#include <filesystem>
#include <list>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

// Converts UTF-8 'text' to a wide string.
std::wstring UTF8ToWideString( const std::string& text );

// Converts wide 'text' to UTF-8.
std::string WideStringToUTF8( const std::wstring& text );

// Converts default Windows ANSI code page 'text' to a wide string.
std::wstring AnsiCodePageToWideString( const std::string& text );

// Converts wide 'text' to the default Windows ANSI code page.
std::string WideStringToAnsiCodePage( const std::wstring& text );

// Converts 'text' to a wide string using the 'codePage'.
std::wstring CodePageToWideString( const std::string& text, const UINT codePage );

// Converts 'text' to UTF-8 using the 'codePage'.
std::string CodePageToUTF8( const std::string& text, const UINT codePage );

// Converts 'text' to lowercase.
std::wstring WideStringToLower( const std::wstring& text );

// Converts 'text' to uppercase.
std::wstring WideStringToUpper( const std::wstring& text );

// Converts 'text' to lowercase.
std::string StringToLower( const std::string& text );

// Converts 'text' to uppercase.
std::string StringToUpper( const std::string& text );

// Converts a byte array to a base64 encoded string.
// 'bytes' - byte array.
// 'byteCount' - number of bytes.
std::string Base64Encode( const BYTE* bytes, const int byteCount );

// Converts a base64 encoded 'text' to a byte array.
std::vector<BYTE> Base64Decode( const std::string& text );

#ifndef _CONSOLE // Functionality that is not required by the shelltag console application

// Converts a file size to a string.
// 'instance' - module instance handle.
// 'filesize' - file size to convert.
std::wstring FilesizeToString( const HINSTANCE instance, const long long filesize );

// Converts a duration to a string.
// 'instance' - module instance handle.
// 'duration' - duration to convert.
// 'colonDelimited' - true to delimit with colons, false to delimit with resource strings.
std::wstring DurationToString( const HINSTANCE instance, const double duration, const bool colonDelimited );

// Converts a bitrate to a string.
// 'instance' - module instance handle.
// 'bitrate' - bitrate to convert.
std::wstring BitrateToString( const HINSTANCE instance, const float bitrate );

// Converts a sample rate to a string.
// 'instance' - module instance handle.
// 'samplerate' - sample rate to convert.
// 'kHz' - true to convert to kHz, false to convert to Hz.
std::wstring SamplerateToString( const HINSTANCE instance, const long samplerate, const bool kHz = true );

// Converts a file time to a string.
// 'instance' - module instance handle.
// 'filetime' - file time to convert.
std::wstring FiletimeToString( const long long filetime );

// Converts a gain value to a string.
// 'instance' - module instance handle.
// 'gain' - gain value to convert.
std::wstring GainToString( const HINSTANCE instance, const float gain );

// Converts a 'gain' value to a string (returns an empty string if the gain is not valid).
std::string GainToString( const HINSTANCE instance, const std::optional<float> gain );

// Generates a GUID.
GUID GenerateGUID();

// Generates a GUID string.
std::string GenerateGUIDString();

// Replaces all occurences of the 'original' substring with 'replacement' in 'text'.
void WideStringReplace( std::wstring& text, const std::wstring& original, const std::wstring& replacement );

// Splits 'text' on the 'delimiter', returning the string parts (or the original string as a single part if it is not delimited).
std::list<std::wstring> WideStringSplit( const std::wstring& text, const wchar_t delimiter );

// Joins 'parts' using the 'delimiter', returning the delimited string.
std::wstring WideStringJoin( const std::list<std::wstring>& parts, const wchar_t delimiter );

// Gets the system DPI scaling factor.
float GetDPIScaling();

// Returns a random number in the range ['minimum','maximum'].
long long GetRandomNumber( const long long minimum, const long long maximum );

// Gets the random number engine.
std::default_random_engine& GetRandomEngine();

// Returns whether the 'folder' exists.
bool FolderExists( const std::wstring& folder );

// Replaces invalid characters in 'filename' with 'replacement'.
// 'replaceFolderDelimiters' - whether folder delimiters should be replaced.
void WideStringReplaceInvalidFilenameCharacters( std::wstring& filename, const std::wstring& replacement, const bool replaceFolderDelimiters );

// Centres a 'dialog' with respect to its parent window, or the desktop window if the parent is not visible.
void CentreDialog( const HWND dialog );

// Appends the output device name to the caption of a device settings 'dialog'.
// 'deviceName' - device name, or an empty string for the (unresolved) default device.
void SetDeviceCaption( const HWND dialog, const std::wstring& deviceName );

// Returns the natural height of a combo box, using the 'dialog' font.
int GetDialogComboBoxHeight( const HWND dialog );

// Returns the vertical inset, in pixels, between the window edge and the visible frame of a themed push button.
int GetPushButtonInset();

// Returns the push button height to use in a 'dialog' (this is slightly taller than a combo box, by an even number of pixels).
int GetDialogButtonHeight( const HWND dialog );

// Lays out the text controls of a 'dialog', so that they are consistent across all dialogs:
// - single line edit controls are given the same height as a combo box (keeping their vertical centre);
// - push buttons are given the same height as a combo box, and aligned with an edit control or combo box on the same row (otherwise keeping their vertical centre);
// - single line edit controls have their text vertically centred;
// - labels which precede an edit control or combo box (on the same row) are vertically aligned with the control text.
// This should be called after dark mode has been applied to the dialog.
void LayoutDialogTextControls( const HWND dialog );

// Returns the 'filename' extension in lowercase.
std::wstring GetFileExtension( const std::wstring& filename );

// Returns whether the 'filename' represents a URI with a FTP, HTTP or HTTPS scheme.
bool IsURL( const std::wstring filename );

// Sets the accessible name of a window.
// 'instance' - module instance handle.
// 'hwnd' - window handle.
// 'stringID' - string resource ID.
void SetWindowAccessibleName( const HINSTANCE instance, const HWND hwnd, const UINT stringID );

// Returns whether 'value1' and 'value2' are equal within the 'tolerance'.
bool AreRoughlyEqual( const float value1, const float value2, const float tolerance );

// Calculates a hash for a 'value' using the 'algorithm'.
// Returns a base64 encoded string if 'base64encode' is true, else the hex-encoded hash value.
std::string CalculateHash( const std::string& value, const ALG_ID algorithm, const bool base64encode );

// File chooser filter.
struct FileFilter {
	// Filter description.
	std::wstring Description;
	// Semicolon delimited wildcard patterns (e.g. "*.m3u;*.pls").
	std::wstring Patterns;
};

// File chooser filters.
using FileFilters = std::vector<FileFilter>;

// Launches a file chooser for the selection of an existing file.
// 'hwnd' - parent window handle.
// 'title' - dialog title (or an empty string for the default title).
// 'filters' - file filters (the first filter is initially selected).
// 'initialFolder' - initial folder location (or an empty path for the default location).
// Returns the file path on success, an empty path on failure.
std::filesystem::path ChooseFileToOpen( const HWND hwnd, const std::wstring& title, const FileFilters& filters, const std::filesystem::path& initialFolder );

// Launches a file chooser for the selection of one or more existing files.
// 'hwnd' - parent window handle.
// 'title' - dialog title (or an empty string for the default title).
// 'filters' - file filters (the first filter is initially selected).
// 'initialFolder' - initial folder location (or an empty path for the default location).
// Returns the file paths on success, an empty list on failure.
std::vector<std::filesystem::path> ChooseFilesToOpen( const HWND hwnd, const std::wstring& title, const FileFilters& filters, const std::filesystem::path& initialFolder );

// Launches a file chooser for the selection of a file to save.
// 'hwnd' - parent window handle.
// 'title' - dialog title (or an empty string for the default title).
// 'filters' - file filters (the first filter is initially selected).
// 'initialFolder' - initial folder location (or an empty path for the default location).
// 'initialFilename' - initial file name (or an empty string for no initial file name).
// 'defaultExtension' - extension to append if the user does not supply one, without the leading period (or an empty string for none).
// 'selectedFilter' - out, the one-based index of the selected filter (can be nullptr if not required).
// Returns the file path on success, an empty path on failure.
std::filesystem::path ChooseFileToSave( const HWND hwnd, const std::wstring& title, const FileFilters& filters, const std::filesystem::path& initialFolder,
	const std::wstring& initialFilename, const std::wstring& defaultExtension, UINT* selectedFilter = nullptr );

// Launches a file chooser for the selection of an artwork image.
// 'instance' - module instance handle.
// 'hwnd' - parent window handle.
// 'initialFolder' - initial folder location.
// Returns the file path on success, an empty path on failure.
std::filesystem::path ChooseArtwork( const HINSTANCE instance, const HWND hwnd, const std::filesystem::path& initialFolder );

// Launches a file chooser for the selection of a folder.
// 'hwnd' - parent window handle.
// 'title' - dialog title (or an empty string for the default title).
// 'initialFolder' - initial folder location (or an empty path for the default location).
// Returns the folder path on success, an empty path on failure.
std::filesystem::path ChooseFolder( const HWND hwnd, const std::wstring& title, const std::filesystem::path& initialFolder );

// Launches a colour chooser dialog.
// 'hwnd' - parent window handle.
// 'initialColour' - initial colour.
// 'customColours' - custom colours.
// Returns an optional colour value, if a different colour than the initial colour was chosen.
std::optional<COLORREF> ChooseColour( const HWND hwnd, const COLORREF initialColour, COLORREF* customColours );

// Creates a flat colour bitmap from an icon resource (32-bit, with transparency).
// 'instance' - module instance handle.
// 'iconID' - icon resource ID.
// 'size' - pixel size.
// 'colour' - colour value.
// 'alpha' - alpha value.
// Returns the bitmap handle on success (to be deleted by the caller), or nullptr on failure.
HBITMAP CreateColourBitmap( const HINSTANCE instance, const UINT iconID, const int size, const COLORREF colour, const BYTE alpha = 255 );

// Creates a flat colour bitmap from an icon resource (32-bit, with transparency).
// 'instance' - module instance handle.
// 'iconID' - icon resource ID.
// 'width' - pixel width.
// 'height' - pixel height.
// 'colour' - colour value.
// 'alpha' - alpha value.
// Returns the bitmap handle on success (to be deleted by the caller), or nullptr on failure.
HBITMAP CreateColourBitmap( const HINSTANCE instance, const UINT iconID, const int width, const int height, const COLORREF colour, const BYTE alpha = 255 );

// Returns whether high contrast mode is active.
bool IsHighContrastActive();

// Returns whether the Windows classic theme is active.
bool IsClassicThemeActive();

// Returns the system window text colour.
COLORREF GetSystemTextColour();

// Returns the system window background colour.
COLORREF GetSystemWindowColour();

// Returns the system highlight colour.
COLORREF GetSystemHighlightColour();

// Returns whether the OS is Windows 10 (or later).
bool IsWindows10();

// Returns the last modified time for a file.
FILETIME GetLastModifiedTime( const std::filesystem::path& filepath );

// Sets the last modified time for a file.
void SetLastModifiedTime( const std::filesystem::path& filepath, const FILETIME lastModified );

// Deletes the 'files' (which must be fully qualified paths), using the parent 'hwnd' window handle.
// Returns whether the delete file operation proceeded.
bool DeleteFiles( const std::set<std::filesystem::path> files, const HWND hwnd );

// Returns all the files in the 'folder' and its subfolders (any subfolders which cannot be accessed are skipped).
std::set<std::filesystem::path> GetFolderFiles( const std::filesystem::path& folder );

// Converts a floating point sample 'value' to 24-bit (clamping any value outside the range -1.0 to +1.0).
inline int32_t FloatTo24( const float value )
{
	const float scaledValue = value * 8388608;
	const int32_t result = ( scaledValue > static_cast<float>( 8388607 ) ) ? 8388607 :
		( ( scaledValue < static_cast<float>( -8388608 ) ) ? -8388608 : static_cast<int32_t>( scaledValue ) );
	return result;
}

// Converts a floating point sample 'value' to 16-bit (clamping any value outside the range -1.0 to +1.0).
inline int16_t FloatTo16( const float value )
{
	const float scaledValue = value * 32768;
	const int16_t result = ( scaledValue > static_cast<float>( 32767 ) ) ? 32767 :
		( ( scaledValue < static_cast<float>( -32768 ) ) ? -32768 : static_cast<int16_t>( scaledValue ) );
	return result;
}

// Converts a floating point sample 'value' to signed 8-bit (clamping any value outside the range -1.0 to +1.0).
inline int8_t FloatToSigned8( const float value )
{
	const float scaledValue = value * 128;
	const int8_t result = ( scaledValue > static_cast<float>( 127 ) ) ? 127 :
		( ( scaledValue < static_cast<float>( -128 ) ) ? -128 : static_cast<int8_t>( scaledValue ) );
	return result;
}

// Converts a floating point sample 'value' to unsigned 8-bit (clamping any value outside the range -1.0 to +1.0).
inline uint8_t FloatToUnsigned8( const float value )
{
	const float scaledValue = ( value + 1.0f ) * 128;
	const uint8_t result = ( scaledValue > static_cast<float>( 255 ) ) ? 255 :
		( ( scaledValue < static_cast<float>( 0 ) ) ? 0 : static_cast<uint8_t>( scaledValue ) );
	return result;
}

// Converts a signed 64-bit 'value' to a floating point value in the range -1.0 to +1.0.
inline float Signed64ToFloat( const int64_t value )
{
	return static_cast<float>( value ) / 0x8000000000000000ull;
}

// Converts a signed 32-bit 'value' to a floating point value in the range -1.0 to +1.0.
inline float Signed32ToFloat( const int32_t value )
{
	return static_cast<float>( value ) / 0x80000000ul;
}

// Converts a signed 16-bit 'value' to a floating point value in the range -1.0 to +1.0.
inline float Signed16ToFloat( const int16_t value )
{
	return static_cast<float>( value ) / 0x8000;
}

// Converts an unsigned 8-bit 'value' to a floating point value in the range -1.0 to +1.0.
inline float Unsigned8ToFloat( const uint8_t value )
{
	return static_cast<float>( static_cast<int>( value ) - 0x80 ) / 0x80;
}

// Returns the current timestamp (the number of 100-nanosecond intervals since January 1, 1601 UTC).
inline long long GetCurrentTimestamp()
{
	FILETIME fileTime = {};
	GetSystemTimeAsFileTime( &fileTime );
	return ( static_cast<long long>( fileTime.dwHighDateTime ) << 32 ) + fileTime.dwLowDateTime;
}

// Returns 'str' stripped of any leading or trailing whitespace.
template <typename T>
T StripWhitespace( const T& str )
{
	const T kWhitespace{ ' ', '\t' };
	const auto start = str.find_first_not_of( kWhitespace );
	const auto end = str.find_last_not_of( kWhitespace );
	if ( ( T::npos != start ) && ( T::npos != end ) )
		return str.substr( start, 1 + end - start );
	return {};
}

// Returns 'str' stripped of any enclosing double quotes.
template <typename T>
T StripQuotes( const T& str )
{
	return ( ( str.size() >= 2 ) && str.starts_with( '"' ) && str.ends_with( '"' ) ) ? str.substr( 1, str.size() - 2 ) : str;
}

// Gets image information.
// 'image' - base64 encoded image.
// 'mimeType' - out, MIME type.
// 'width' - out, width in pixels.
// 'height' - out, height in pixels.
// 'depth' - out, bits per pixel.
// 'colours' - out, number of colours (for palette indexed images).
void GetImageInformation( const std::string& image, std::string& mimeType, int& width, int& height, int& depth, int& colours );

// Converts 'image' to a base64 encoded form, converting non-PNG/JPG/GIF/WebP/AVIF images to PNG format.
std::string ConvertImage( const std::vector<BYTE>& image );

// Returns whether 'image' is in WebP format.
bool IsWebPImage( const std::vector<BYTE>& image );

// Returns whether 'image' is in AVIF format.
bool IsAVIFImage( const std::vector<BYTE>& image );

// Creates a bitmap from 'image', which can be in any format supported by GDI+, or WebP or AVIF format.
// Returns the bitmap, or nullptr if the image could not be decoded.
std::unique_ptr<Gdiplus::Bitmap> CreateBitmapFromImage( const std::vector<BYTE>& image );

// Creates a bitmap from the image file 'filename', which can be in any format supported by GDI+, or WebP or AVIF format.
// Returns the bitmap, or nullptr if the image could not be loaded.
std::unique_ptr<Gdiplus::Bitmap> CreateBitmapFromFile( const std::filesystem::path& filename );

// Converts 'image' to JPEG format, with an encoder 'quality' from 0 to 100.
// Any transparent areas of the image are drawn over a white background.
// Returns the JPEG image, or an empty vector if the image could not be converted.
std::vector<BYTE> ConvertImageToJPEG( const std::vector<BYTE>& image, const ULONG quality );

// Returns whether 'image' is in JPEG format.
bool IsJPEGImage( const std::vector<BYTE>& image );

#endif // !_CONSOLE
