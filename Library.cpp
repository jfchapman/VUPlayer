#include "Library.h"

#include "Utility.h"
#include "VUPlayer.h"

#include <iomanip>
#include <list>
#include <sstream>

Library::Library( Database& database, const Handlers& handlers ) :
	m_Database( database ),
	m_Handlers( handlers ),
	m_PendingTags(),
	m_LastTagWriteTime( 0 ),
	m_TagsWritten(),
	m_TagsWrittenMutex(),
	m_MediaColumns( {
		Columns::value_type( "Filename", Column::Filename ),
		Columns::value_type( "Filetime", Column::Filetime ),
		Columns::value_type( "Filesize", Column::Filesize ),
		Columns::value_type( "Duration", Column::Duration ),
		Columns::value_type( "SampleRate", Column::SampleRate ),
		Columns::value_type( "BitsPerSample", Column::BitsPerSample ),
		Columns::value_type( "Channels", Column::Channels ),
		Columns::value_type( "Artist", Column::Artist ),
		Columns::value_type( "Title", Column::Title ),
		Columns::value_type( "Album", Column::Album ),
		Columns::value_type( "Genre", Column::Genre ),
		Columns::value_type( "Year", Column::Year ),
		Columns::value_type( "Comment", Column::Comment ),
		Columns::value_type( "Track", Column::Track ),
		Columns::value_type( "Version", Column::Version ),
		Columns::value_type( "GainTrack", Column::GainTrack ),
		Columns::value_type( "GainAlbum", Column::GainAlbum ),
		Columns::value_type( "Artwork", Column::Artwork ),
		Columns::value_type( "Bitrate", Column::Bitrate ),
		Columns::value_type( "Composer", Column::Composer ),
		Columns::value_type( "Conductor", Column::Conductor ),
		Columns::value_type( "Publisher", Column::Publisher ),
		Columns::value_type( "PlayCount", Column::PlayCount )
		} ),
	m_CDDAColumns( {
		Columns::value_type( "CDDB", Column::CDDB ),
		Columns::value_type( "Track", Column::Track ),
		Columns::value_type( "Filesize", Column::Filesize ),
		Columns::value_type( "Duration", Column::Duration ),
		Columns::value_type( "Artist", Column::Artist ),
		Columns::value_type( "Title", Column::Title ),
		Columns::value_type( "Album", Column::Album ),
		Columns::value_type( "Genre", Column::Genre ),
		Columns::value_type( "Year", Column::Year ),
		Columns::value_type( "Comment", Column::Comment ),
		Columns::value_type( "GainTrack", Column::GainTrack ),
		Columns::value_type( "GainAlbum", Column::GainAlbum ),
		Columns::value_type( "Artwork", Column::Artwork ),
		Columns::value_type( "Composer", Column::Composer ),
		Columns::value_type( "Conductor", Column::Conductor ),
		Columns::value_type( "Publisher", Column::Publisher ),
		Columns::value_type( "PlayCount", Column::PlayCount )
		} )
{
	m_CueColumns = m_MediaColumns;
	m_CueColumns.insert( { "CueStart", Column::CueStart } );
	m_CueColumns.insert( { "CueEnd", Column::CueEnd } );

	// Generate the matching fields for union queries (note that cue columns is a superset of media columns).
	for ( const auto& [columnName, columnType] : m_CueColumns ) {
		m_CueFields += columnName + ',';
		if ( const auto column = m_MediaColumns.find( columnName ); m_MediaColumns.end() == column ) {
			m_MediaFields += "NULL AS ";
		}
		m_MediaFields += columnName + ',';
	}
	m_CueFields.pop_back();
	m_MediaFields.pop_back();

	UpdateDatabase();
}

Library::~Library()
{
	for ( const auto& filename : m_PendingTags ) {
		if ( MediaInfo mediaInfo( filename ); GetMediaInfo( mediaInfo, false /*scanMedia*/, false /*sendNotification*/ ) ) {
			if ( m_Handlers.SetTags( mediaInfo, *this ) ) {
				GetDecoderInfo( mediaInfo, false /*getTags*/ );
				UpdateMediaLibrary( mediaInfo );
			}
		}
	}
}

void Library::UpdateDatabase()
{
	UpdateMediaTable( false /*cuesTable*/ );
	UpdateMediaTable( true /*cuesTable*/ );
	UpdateCDDATable();
	UpdateArtworkTable();
	CreateIndices();
}

void Library::UpdateMediaTable( const bool cuesTable )
{
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		// Create the appropriate table, if necessary.
		const std::string tableName = cuesTable ? "Cues" : "Media";
		std::string createTableQuery = "CREATE TABLE IF NOT EXISTS " + tableName + "(";
		if ( cuesTable ) {
			for ( const auto& iter : m_CueColumns ) {
				const std::string& columnName = iter.first;
				createTableQuery += columnName + ",";
			}
			createTableQuery += "PRIMARY KEY(Filename,CueStart,CueEnd));";
		} else {
			for ( const auto& iter : m_MediaColumns ) {
				const std::string& columnName = iter.first;
				createTableQuery += columnName + ",";
			}
			createTableQuery += "PRIMARY KEY(Filename));";
		}
		sqlite3_exec( database, createTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );

		// Check the columns in the media table.
		const std::string tableInfoQuery = "PRAGMA table_info('" + tableName + "')";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, tableInfoQuery.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			Columns missingColumns( cuesTable ? m_CueColumns : m_MediaColumns );
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				const int columnCount = sqlite3_column_count( stmt );
				for ( int columnIndex = 0; columnIndex < columnCount; columnIndex++ ) {
					const std::string columnName = sqlite3_column_name( stmt, columnIndex );
					if ( columnName == "name" ) {
						if ( const unsigned char* text = sqlite3_column_text( stmt, columnIndex ); nullptr != text ) {
							const std::string name = reinterpret_cast<const char*>( text );
							missingColumns.erase( name );
						}
						break;
					}
				}
			}
			sqlite3_finalize( stmt );

			if ( !missingColumns.empty() ) {
				if ( missingColumns.find( "Filename" ) != missingColumns.end() ) {
					// No primary index, just drop the table and recreate.
					const std::string dropTableQuery = "DROP TABLE " + tableName + ";";
					sqlite3_exec( database, dropTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
					sqlite3_exec( database, createTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
				} else {
					for ( const auto& iter : missingColumns ) {
						std::string addColumnQuery = "ALTER TABLE " + tableName + " ADD COLUMN ";
						addColumnQuery += iter.first + ";";
						sqlite3_exec( database, addColumnQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
					}
				}
			}
		}
	}
}

void Library::UpdateCDDATable()
{
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		// Create the CDDA table (if necessary).
		std::string createTableQuery = "CREATE TABLE IF NOT EXISTS CDDA(";
		for ( const auto& iter : m_CDDAColumns ) {
			const std::string& columnName = iter.first;
			createTableQuery += columnName + ",";
		}
		createTableQuery += "PRIMARY KEY(CDDB,Track));";
		sqlite3_exec( database, createTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );

		// Check the columns in the CDDA table.
		const std::string tableInfoQuery = "PRAGMA table_info('CDDA')";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, tableInfoQuery.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			Columns missingColumns( m_CDDAColumns );
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				const int columnCount = sqlite3_column_count( stmt );
				for ( int columnIndex = 0; columnIndex < columnCount; columnIndex++ ) {
					const std::string columnName = sqlite3_column_name( stmt, columnIndex );
					if ( columnName == "name" ) {
						if ( const unsigned char* text = sqlite3_column_text( stmt, columnIndex ); nullptr != text ) {
							const std::string name = reinterpret_cast<const char*>( text );
							missingColumns.erase( name );
						}
						break;
					}
				}
			}
			sqlite3_finalize( stmt );

			if ( !missingColumns.empty() ) {
				if ( ( missingColumns.find( "CDDB" ) != missingColumns.end() ) || ( missingColumns.find( "Track" ) != missingColumns.end() ) ) {
					// No primary index, just drop the table and recreate.
					const std::string dropTableQuery = "DROP TABLE CDDA;";
					sqlite3_exec( database, dropTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
					sqlite3_exec( database, createTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
				} else {
					for ( const auto& iter : missingColumns ) {
						std::string addColumnQuery = "ALTER TABLE CDDA ADD COLUMN ";
						addColumnQuery += iter.first + ";";
						sqlite3_exec( database, addColumnQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
					}
				}
			}
		}
	}
}

void Library::UpdateArtworkTable()
{
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		// Create the artwork table (if necessary).
		const std::string artworkTableQuery = "CREATE TABLE IF NOT EXISTS Artwork(ID,Size,Image, PRIMARY KEY(ID));";
		sqlite3_exec( database, artworkTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );

		// Check the columns in the artwork table.
		const std::string columnsInfoQuery = "PRAGMA table_info('Artwork')";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, columnsInfoQuery.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			std::set<std::string> columns;
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				const int columnCount = sqlite3_column_count( stmt );
				for ( int columnIndex = 0; columnIndex < columnCount; columnIndex++ ) {
					const std::string columnName = sqlite3_column_name( stmt, columnIndex );
					if ( columnName == "name" ) {
						if ( const unsigned char* text = sqlite3_column_text( stmt, columnIndex ); nullptr != text ) {
							const std::string name = reinterpret_cast<const char*>( text );
							columns.insert( name );
						}
						break;
					}
				}
			}
			sqlite3_finalize( stmt );

			if ( ( columns.find( "ID" ) == columns.end() ) || ( columns.find( "Size" ) == columns.end() ) || ( columns.find( "Image" ) == columns.end() ) ) {
				// Drop the table and recreate
				const std::string dropTableQuery = "DROP TABLE Artwork;";
				sqlite3_exec( database, dropTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
				sqlite3_exec( database, artworkTableQuery.c_str(), NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
			}
		}
	}
}

void Library::CreateIndices()
{
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		constexpr char artistIndex[] = "CREATE INDEX IF NOT EXISTS MediaIndex_Artist ON Media(Artist);";
		sqlite3_exec( database, artistIndex, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
		constexpr char composerIndex[] = "CREATE INDEX IF NOT EXISTS MediaIndex_Composer ON Media(Composer);";
		sqlite3_exec( database, composerIndex, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
		constexpr char conductorIndex[] = "CREATE INDEX IF NOT EXISTS MediaIndex_Conductor ON Media(Conductor);";
		sqlite3_exec( database, conductorIndex, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
		constexpr char publisherIndex[] = "CREATE INDEX IF NOT EXISTS MediaIndex_Publisher ON Media(Publisher);";
		sqlite3_exec( database, publisherIndex, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );

		constexpr char artistCues[] = "CREATE INDEX IF NOT EXISTS CuesIndex_Artist ON Cues(Artist);";
		sqlite3_exec( database, artistCues, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
		constexpr char composerCues[] = "CREATE INDEX IF NOT EXISTS CuesIndex_Composer ON Cues(Composer);";
		sqlite3_exec( database, composerCues, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
		constexpr char conductorCues[] = "CREATE INDEX IF NOT EXISTS CuesIndex_Conductor ON Cues(Conductor);";
		sqlite3_exec( database, conductorCues, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
		constexpr char publisherCues[] = "CREATE INDEX IF NOT EXISTS CuesIndex_Publisher ON Cues(Publisher);";
		sqlite3_exec( database, publisherCues, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );

		constexpr char artworkIndex[] = "CREATE INDEX IF NOT EXISTS ArtworkIndex_Size ON Artwork(Size);";
		sqlite3_exec( database, artworkIndex, NULL /*callback*/, NULL /*arg*/, NULL /*errMsg*/ );
	}
}

bool Library::GetMediaInfo( MediaInfo& mediaInfo, const bool scanMedia, const bool sendNotification )
{
	bool success = false;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		MediaInfo info( mediaInfo );
		MediaInfo previousInfo( mediaInfo );
		std::string query;
		if ( MediaInfo::Source::CDDA == info.GetSource() ) {
			query = "SELECT * FROM CDDA WHERE CDDB=?1 AND Track=?2;";
		} else {
			if ( mediaInfo.GetCueStart() ) {
				query = "SELECT * FROM Cues WHERE Filename=?1 AND CueStart=?2 AND CueEnd=?3;";
			} else {
				query = "SELECT * FROM Media WHERE Filename=?1;";
			}
		}
		sqlite3_stmt* stmt = nullptr;
		success = ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) );
		if ( success ) {
			if ( MediaInfo::Source::CDDA == info.GetSource() ) {
				success = ( SQLITE_OK == sqlite3_bind_int( stmt, 1 /*param*/, static_cast<int>( info.GetCDDB() ) ) ) && ( SQLITE_OK == sqlite3_bind_int( stmt, 2 /*param*/, static_cast<int>( info.GetTrack() ) ) );
			} else {
				if ( mediaInfo.GetCueStart() ) {
					success = ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( info.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
						( SQLITE_OK == sqlite3_bind_int64( stmt, 2 /*param*/, *info.GetCueStart() ) ) && ( SQLITE_OK == sqlite3_bind_int64( stmt, 3 /*param*/, info.GetCueEnd().value_or( -1 ) ) );
				} else {
					success = ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( info.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) );
				}
			}
			if ( success ) {
				// Should be a maximum of one entry.
				const int result = sqlite3_step( stmt );
				success = ( SQLITE_ROW == result );
				if ( success ) {
					const bool missingData = !ExtractMediaInfo( stmt, info );
					previousInfo = info;
					if ( scanMedia && ( MediaInfo::Source::File == info.GetSource() ) ) {
						if ( missingData ) {
							if ( GetDecoderInfo( info, true /*getTags*/ ) ) {
								UpdateMediaLibrary( info );
								if ( sendNotification ) {
									if ( VUPlayer* vuplayer = VUPlayer::Get(); nullptr != vuplayer ) {
										vuplayer->OnMediaUpdated( previousInfo, info /*updatedInfo*/ );
									}
								}
							}
						} else {
							// If the file has changed, the existing library entry is retained and refreshed from the file (only fields with a matching file tag are replaced).
							long long filetime = 0;
							long long filesize = 0;
							GetFileInfo( info.GetFilename(), filetime, filesize );
							success = ( info.GetFiletime() == filetime ) && ( info.GetFilesize() == filesize );
						}
					}
				}

				if ( !success && scanMedia && ( MediaInfo::Source::File == info.GetSource() ) ) {
					success = GetDecoderInfo( info, true /*getTags*/ );
					if ( success ) {
						success = UpdateMediaLibrary( info );
						if ( success && sendNotification ) {
							if ( VUPlayer* vuplayer = VUPlayer::Get(); nullptr != vuplayer ) {
								vuplayer->OnMediaUpdated( previousInfo, info /*updatedInfo*/ );
							}
						}
					}
				}

				if ( success ) {
					mediaInfo = info;
				}
			}
			sqlite3_finalize( stmt );
		}
	}
	return success;
}

bool Library::GetFileInfo( const std::wstring& filename, long long& lastModified, long long& fileSize ) const
{
	bool success = false;
	if ( !IsURL( filename ) ) {
		fileSize = 0;
		lastModified = 0;
		const DWORD shareMode = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
		const HANDLE handle = CreateFile( filename.c_str(), GENERIC_READ, shareMode, NULL /*security*/, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL /*template*/ );
		if ( INVALID_HANDLE_VALUE != handle ) {
			LARGE_INTEGER size = {};
			if ( GetFileSizeEx( handle, &size ) ) {
				fileSize = static_cast<long long>( size.QuadPart );
			}
			FILETIME lastWriteTime = {};
			if ( GetFileTime( handle, NULL /*creationTime*/, NULL /*lastAccessTime*/, &lastWriteTime ) ) {
				lastModified = ( static_cast<long long>( lastWriteTime.dwHighDateTime ) << 32 ) + lastWriteTime.dwLowDateTime;
			}
			CloseHandle( handle );
			success = true;
		}
	}
	return success;
}

bool Library::GetDecoderInfo( MediaInfo& mediaInfo, const bool getTags )
{
	bool success = false;
	std::optional<MediaInfo> lastCueFileInfo;
	if ( mediaInfo.GetCueStart() ) {
		std::lock_guard<std::mutex> lock( m_LastCueFileInfoMutex );
		if ( m_LastCueFileInfo && ( mediaInfo.GetFilename() == m_LastCueFileInfo->GetFilename() ) ) {
			lastCueFileInfo = m_LastCueFileInfo;
		}
	}
	if ( lastCueFileInfo ) {
		// Use previously cached information for the CUE file entry, rather than scanning the backing file again.
		mediaInfo.SetFiletime( lastCueFileInfo->GetFiletime() );
		mediaInfo.SetFilesize( lastCueFileInfo->GetFilesize( false /*applyCues*/ ) );
		mediaInfo.SetDuration( lastCueFileInfo->GetDuration( false /*applyCues*/ ) );
		mediaInfo.SetSampleRate( lastCueFileInfo->GetSampleRate() );
		mediaInfo.SetChannels( lastCueFileInfo->GetChannels() );
		mediaInfo.SetBitsPerSample( lastCueFileInfo->GetBitsPerSample() );
		mediaInfo.SetBitrate( lastCueFileInfo->GetBitrate( false /*calculate*/ ) );
		mediaInfo.SetGainTrack( lastCueFileInfo->GetGainTrack() );
		mediaInfo.SetGainAlbum( lastCueFileInfo->GetGainAlbum() );
		mediaInfo.SetVersion( lastCueFileInfo->GetVersion() );
		mediaInfo.SetArtworkID( lastCueFileInfo->GetArtworkID( false /*checkFolder*/ ) );
		if ( mediaInfo.GetYear() <= 0 )
			mediaInfo.SetYear( lastCueFileInfo->GetYear() );
		if ( mediaInfo.GetTitle().empty() )
			mediaInfo.SetTitle( lastCueFileInfo->GetTitle() );
		if ( mediaInfo.GetArtist().empty() )
			mediaInfo.SetArtist( lastCueFileInfo->GetArtist() );
		if ( mediaInfo.GetAlbum().empty() )
			mediaInfo.SetAlbum( lastCueFileInfo->GetAlbum() );
		if ( mediaInfo.GetGenre().empty() )
			mediaInfo.SetGenre( lastCueFileInfo->GetGenre() );
		if ( mediaInfo.GetComposer().empty() )
			mediaInfo.SetComposer( lastCueFileInfo->GetComposer() );
		if ( mediaInfo.GetConductor().empty() )
			mediaInfo.SetConductor( lastCueFileInfo->GetConductor() );
		if ( mediaInfo.GetPublisher().empty() )
			mediaInfo.SetPublisher( lastCueFileInfo->GetPublisher() );
		if ( mediaInfo.GetComment().empty() )
			mediaInfo.SetComment( lastCueFileInfo->GetComment() );
		success = true;
	} else {
		// Get the file information first, so that it is up to date even if a decoder cannot be opened (e.g. if the file is temporarily locked after writing tags).
		if ( long long filetime = 0, filesize = 0; GetFileInfo( mediaInfo.GetFilename(), filetime, filesize ) ) {
			mediaInfo.SetFiletime( filetime );
			mediaInfo.SetFilesize( filesize );
		}

		Decoder::Ptr stream = m_Handlers.OpenDecoder( mediaInfo, Decoder::Context::Temporary, false /*applyCues*/ );
		if ( stream ) {
			mediaInfo.SetBitsPerSample( stream->GetBPS() );
			mediaInfo.SetChannels( stream->GetChannels() );
			mediaInfo.SetDuration( stream->GetDuration() );
			mediaInfo.SetSampleRate( stream->GetSampleRate() );
			mediaInfo.SetBitrate( stream->GetBitrate() );

			if ( getTags ) {
				std::optional<MediaInfo> cueInfo = mediaInfo.GetCueStart() ? std::make_optional( mediaInfo ) : std::nullopt;
				Tags tags;
				if ( m_Handlers.GetTags( mediaInfo.GetFilename(), tags ) ) {
					UpdateMediaInfoFromTags( mediaInfo, tags );
					if ( cueInfo ) {
						if ( cueInfo->GetTrack() > 0 )
							mediaInfo.SetTrack( cueInfo->GetTrack() );
						if ( cueInfo->GetYear() > 0 )
							mediaInfo.SetYear( cueInfo->GetYear() );
						if ( !cueInfo->GetTitle().empty() )
							mediaInfo.SetTitle( cueInfo->GetTitle() );
						if ( !cueInfo->GetArtist().empty() )
							mediaInfo.SetArtist( cueInfo->GetArtist() );
						if ( !cueInfo->GetAlbum().empty() )
							mediaInfo.SetAlbum( cueInfo->GetAlbum() );
						if ( !cueInfo->GetGenre().empty() )
							mediaInfo.SetGenre( cueInfo->GetGenre() );
						if ( !cueInfo->GetComposer().empty() )
							mediaInfo.SetComposer( cueInfo->GetComposer() );
						if ( !cueInfo->GetConductor().empty() )
							mediaInfo.SetConductor( cueInfo->GetConductor() );
						if ( !cueInfo->GetPublisher().empty() )
							mediaInfo.SetPublisher( cueInfo->GetPublisher() );
						if ( !cueInfo->GetComment().empty() )
							mediaInfo.SetComment( cueInfo->GetComment() );
					}
				}
			}

			success = true;
		}

		std::lock_guard<std::mutex> lock( m_LastCueFileInfoMutex );
		if ( stream && mediaInfo.GetCueStart() ) {
			m_LastCueFileInfo = mediaInfo;
		} else {
			m_LastCueFileInfo = std::nullopt;
		}
	}
	return success;
}

bool Library::ExtractMediaInfo( sqlite3_stmt* stmt, MediaInfo& mediaInfo )
{
	bool missingData = false;
	if ( nullptr != stmt ) {
		const int columnCount = sqlite3_column_count( stmt );
		// Use cue columns (as a superset of media columns).
		const Columns& columns = m_CueColumns;
		for ( int columnIndex = 0; columnIndex < columnCount; columnIndex++ ) {
			const auto columnIter = columns.find( sqlite3_column_name( stmt, columnIndex ) );
			if ( columnIter != columns.end() ) {
				const bool isNull = ( SQLITE_NULL == sqlite3_column_type( stmt, columnIndex ) );
				const auto column = columnIter->second;
				switch ( column ) {
					case Column::Filename: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetFilename( UTF8ToWideString( text ) );
						}
						break;
					}
					case Column::Filetime: {
						mediaInfo.SetFiletime( static_cast<long long>( sqlite3_column_int64( stmt, columnIndex ) ) );
						break;
					}
					case Column::Filesize: {
						mediaInfo.SetFilesize( static_cast<long long>( sqlite3_column_int64( stmt, columnIndex ) ) );
						break;
					}
					case Column::Duration: {
						mediaInfo.SetDuration( static_cast<float>( sqlite3_column_double( stmt, columnIndex ) ) );
						break;
					}
					case Column::SampleRate: {
						mediaInfo.SetSampleRate( static_cast<long>( sqlite3_column_int( stmt, columnIndex ) ) );
						break;
					}
					case Column::BitsPerSample: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetBitsPerSample( static_cast<long>( sqlite3_column_int( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::Channels: {
						mediaInfo.SetChannels( static_cast<long>( sqlite3_column_int( stmt, columnIndex ) ) );
						break;
					}
					case Column::Artist: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetArtist( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Title: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetTitle( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Album: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetAlbum( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Genre: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetGenre( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Year: {
						if ( isNull ) {
							missingData = true;
						} else {
							mediaInfo.SetYear( static_cast<long>( sqlite3_column_int( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::Comment: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetComment( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Track: {
						if ( isNull ) {
							missingData = true;
						} else {
							mediaInfo.SetTrack( static_cast<long>( sqlite3_column_int( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::Version: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetVersion( UTF8ToWideString( text ) );
						}
						break;
					}
					case Column::GainTrack: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetGainTrack( static_cast<float>( sqlite3_column_double( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::GainAlbum: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetGainAlbum( static_cast<float>( sqlite3_column_double( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::Artwork: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetArtworkID( UTF8ToWideString( text ) );
						}
						break;
					}
					case Column::Bitrate: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetBitrate( static_cast<float>( sqlite3_column_double( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::CueStart: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetCueStart( static_cast<long>( sqlite3_column_int64( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::CueEnd: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetCueEnd( static_cast<long>( sqlite3_column_int64( stmt, columnIndex ) ) );
						}
						break;
					}
					case Column::Composer: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetComposer( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Conductor: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetConductor( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::Publisher: {
						if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, columnIndex ) ); nullptr != text ) {
							mediaInfo.SetPublisher( UTF8ToWideString( text ) );
						} else if ( isNull ) {
							missingData = true;
						}
						break;
					}
					case Column::PlayCount: {
						if ( SQLITE_NULL != sqlite3_column_type( stmt, columnIndex ) ) {
							mediaInfo.SetPlayCount( static_cast<long>( sqlite3_column_int64( stmt, columnIndex ) ) );
						}
						break;
					}
				}
			}
		}
	}
	return !missingData;
}

bool Library::UpdateMediaLibrary( const MediaInfo& mediaInfo )
{
	bool success = false;

	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {

		const Columns& columnMap = GetColumns( mediaInfo );
		const std::string tableName = ( MediaInfo::Source::CDDA == mediaInfo.GetSource() ) ? "CDDA" : ( mediaInfo.GetCueStart() ? "Cues" : "Media" );

		std::string columns = " (";
		std::string values = " VALUES (";
		int param = 0;
		for ( const auto& iter : columnMap ) {
			columns += iter.first + ",";
			values += "?" + std::to_string( ++param ) + ",";
		}
		columns.back() = ')';
		values.back() = ')';
		const std::string query = "REPLACE INTO " + tableName + columns + values + ";";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			param = 0;
			for ( const auto& iter : columnMap ) {
				switch ( iter.second ) {
					case Column::Album: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetAlbum() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Artist: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetArtist() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::BitsPerSample: {
						const auto bps = mediaInfo.GetBitsPerSample();
						if ( bps.has_value() ) {
							sqlite3_bind_int( stmt, ++param, static_cast<int>( bps.value() ) );
						} else {
							sqlite3_bind_null( stmt, ++param );
						}
						break;
					}
					case Column::Channels: {
						sqlite3_bind_int( stmt, ++param, static_cast<int>( mediaInfo.GetChannels() ) );
						break;
					}
					case Column::Comment: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetComment() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Duration: {
						sqlite3_bind_double( stmt, ++param, mediaInfo.GetDuration( false /*applyCues*/ ) );
						break;
					}
					case Column::Filename: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Filesize: {
						sqlite3_bind_int64( stmt, ++param, static_cast<sqlite3_int64>( mediaInfo.GetFilesize() ) );
						break;
					}
					case Column::Filetime: {
						sqlite3_bind_int64( stmt, ++param, static_cast<sqlite3_int64>( mediaInfo.GetFiletime() ) );
						break;
					}
					case Column::GainAlbum: {
						const auto gain = mediaInfo.GetGainAlbum();
						if ( gain.has_value() ) {
							sqlite3_bind_double( stmt, ++param, gain.value() );
						} else {
							sqlite3_bind_null( stmt, ++param );
						}
						break;
					}
					case Column::GainTrack: {
						const auto gain = mediaInfo.GetGainTrack();
						if ( gain.has_value() ) {
							sqlite3_bind_double( stmt, ++param, gain.value() );
						} else {
							sqlite3_bind_null( stmt, ++param );
						}
						break;
					}
					case Column::Genre: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetGenre() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::SampleRate: {
						sqlite3_bind_int( stmt, ++param, static_cast<int>( mediaInfo.GetSampleRate() ) );
						break;
					}
					case Column::Title: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetTitle() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Track: {
						sqlite3_bind_int( stmt, ++param, static_cast<int>( mediaInfo.GetTrack() ) );
						break;
					}
					case Column::Version: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetVersion() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Year: {
						sqlite3_bind_int( stmt, ++param, static_cast<int>( mediaInfo.GetYear() ) );
						break;
					}
					case Column::Artwork: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetArtworkID() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::CDDB: {
						sqlite3_bind_int( stmt, ++param, static_cast<int>( mediaInfo.GetCDDB() ) );
						break;
					}
					case Column::Bitrate: {
						const auto bitrate = mediaInfo.GetBitrate();
						if ( bitrate.has_value() ) {
							sqlite3_bind_double( stmt, ++param, bitrate.value() );
						} else {
							sqlite3_bind_null( stmt, ++param );
						}
						break;
					}
					case Column::CueStart: {
						const auto cue = mediaInfo.GetCueStart();
						sqlite3_bind_int64( stmt, ++param, cue.value_or( -1 ) );
						break;
					}
					case Column::CueEnd: {
						// Cues are part of the primary key in the Cues table, so use a negative value to indicate no cue, rather than null.
						const auto cue = mediaInfo.GetCueEnd();
						sqlite3_bind_int64( stmt, ++param, cue.value_or( -1 ) );
						break;
					}
					case Column::Composer: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetComposer() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Conductor: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetConductor() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::Publisher: {
						sqlite3_bind_text( stmt, ++param, WideStringToUTF8( mediaInfo.GetPublisher() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
						break;
					}
					case Column::PlayCount: {
						sqlite3_bind_int( stmt, ++param, static_cast<int>( mediaInfo.GetPlayCount() ) );
						break;
					}
					default: {
						break;
					}
				}
			}
			const int result = sqlite3_step( stmt );
			success = ( SQLITE_DONE == result );
			sqlite3_finalize( stmt );
		}
	}
	return success;
}

void Library::UpdateMediaTags( const MediaInfo& previousMediaInfo, const MediaInfo& updatedMediaInfo )
{
	const bool updateTags =
		( previousMediaInfo.GetAlbum() != updatedMediaInfo.GetAlbum() ) ||
		( previousMediaInfo.GetArtist() != updatedMediaInfo.GetArtist() ) ||
		( previousMediaInfo.GetComment() != updatedMediaInfo.GetComment() ) ||
		( previousMediaInfo.GetGenre() != updatedMediaInfo.GetGenre() ) ||
		( previousMediaInfo.GetTitle() != updatedMediaInfo.GetTitle() ) ||
		( previousMediaInfo.GetTrack() != updatedMediaInfo.GetTrack() ) ||
		( previousMediaInfo.GetYear() != updatedMediaInfo.GetYear() ) ||
		( previousMediaInfo.GetGainAlbum() != updatedMediaInfo.GetGainAlbum() ) ||
		( previousMediaInfo.GetGainTrack() != updatedMediaInfo.GetGainTrack() ) ||
		( previousMediaInfo.GetArtworkID() != updatedMediaInfo.GetArtworkID() ) ||
		( previousMediaInfo.GetComposer() != updatedMediaInfo.GetComposer() ) ||
		( previousMediaInfo.GetConductor() != updatedMediaInfo.GetConductor() ) ||
		( previousMediaInfo.GetPublisher() != updatedMediaInfo.GetPublisher() );

	if ( updateTags ) {
		MediaInfo mediaInfo( updatedMediaInfo );
		WriteFileTags( mediaInfo );
		UpdateMediaLibrary( mediaInfo );

		VUPlayer* vuplayer = VUPlayer::Get();
		if ( nullptr != vuplayer ) {
			vuplayer->OnMediaUpdated( previousMediaInfo, mediaInfo );
		}
	}
}

void Library::WriteFileTags( MediaInfo& mediaInfo )
{
	if ( ( MediaInfo::Source::File == mediaInfo.GetSource() ) && !mediaInfo.GetCueStart() ) {
		const std::wstring& filename = mediaInfo.GetFilename();
		SetRecentlyWrittenTag( filename );
		if ( m_Handlers.SetTags( mediaInfo, *this ) ) {
			m_PendingTags.erase( filename );
			GetDecoderInfo( mediaInfo, false /*getTags*/ );
		} else {
			m_PendingTags.insert( filename );
		}
	}
}

bool Library::AddArtwork( const std::wstring& id, const std::vector<BYTE>& image )
{
	bool success = false;
	if ( !image.empty() ) {
		sqlite3* database = m_Database.GetDatabase();
		if ( nullptr != database ) {
			sqlite3_stmt* stmt = nullptr;
			const std::string insertQuery = "REPLACE INTO Artwork (ID,Size,Image) VALUES (?1,?2,?3);";
			if ( SQLITE_OK == sqlite3_prepare_v2( database, insertQuery.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
				sqlite3_bind_text( stmt, 1, WideStringToUTF8( id ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT );
				sqlite3_bind_int( stmt, 2, static_cast<int>( image.size() ) );
				sqlite3_bind_blob( stmt, 3, &image[ 0 ], static_cast<int>( image.size() ), SQLITE_STATIC );
				success = ( SQLITE_DONE == sqlite3_step( stmt ) );
				sqlite3_finalize( stmt );
			}
		}
	}
	return success;
}

std::wstring Library::FindArtwork( const std::vector<BYTE>& image )
{
	std::wstring result;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		std::string query = "SELECT ID,Image FROM Artwork WHERE Size=?1;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			if ( SQLITE_OK == sqlite3_bind_int( stmt, 1 /*param*/, static_cast<int>( image.size() ) ) ) {
				while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
					const size_t numBytes = static_cast<size_t>( sqlite3_column_bytes( stmt, 1 /*columnIndex*/ ) );
					if ( ( numBytes == image.size() ) && ( numBytes > 0 ) ) {
						const BYTE* bytes = static_cast<const BYTE*>( sqlite3_column_blob( stmt, 1 /*columnIndex*/ ) );
						if ( nullptr != bytes ) {
							if ( 0 == memcmp( bytes, &image[ 0 ], numBytes ) ) {
								if ( const char* id = reinterpret_cast<const char*>( sqlite3_column_text( stmt, 0 /*columnIndex*/ ) ); nullptr != id ) {
									result = UTF8ToWideString( id );
									break;
								}
							}
						}
					}
				}
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return result;
}

std::vector<BYTE> Library::GetMediaArtwork( const MediaInfo& mediaInfo )
{
	std::vector<BYTE> result;
	const std::wstring artworkID = mediaInfo.GetArtworkID();
	if ( !artworkID.empty() ) {
		sqlite3* database = m_Database.GetDatabase();
		if ( nullptr != database ) {
			const std::string query = "SELECT Image FROM Artwork WHERE ID=?1;";
			sqlite3_stmt* stmt = nullptr;
			if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
				if ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( artworkID ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) {
					if ( SQLITE_ROW == sqlite3_step( stmt ) ) {
						const size_t numBytes = static_cast<size_t>( sqlite3_column_bytes( stmt, 0 /*columnIndex*/ ) );
						if ( numBytes > 0 ) {
							const BYTE* bytes = static_cast<const BYTE*>( sqlite3_column_blob( stmt, 0 /*columnIndex*/ ) );
							if ( nullptr != bytes ) {
								result.resize( numBytes );
								memcpy( &result[ 0 ], bytes, numBytes );
							}
						}
					}
				}
				sqlite3_finalize( stmt );
				stmt = nullptr;
			}
		}
	}
	return result;
}

std::wstring Library::AddArtwork( const std::vector<BYTE>& image )
{
	std::wstring artworkID;
	if ( !image.empty() ) {
		const std::string encodedImage = ConvertImage( image );
		if ( !encodedImage.empty() ) {
			std::vector<BYTE> convertedImage = Base64Decode( encodedImage );
			artworkID = FindArtwork( convertedImage );
			if ( artworkID.empty() ) {
				artworkID = UTF8ToWideString( GenerateGUIDString() );
				if ( !AddArtwork( artworkID, convertedImage ) ) {
					artworkID.clear();
				}
			}
		}
	}
	return artworkID;
}

std::set<std::wstring> Library::GetArtists()
{
	return GetEntities( "Artist" );
}

std::set<std::wstring> Library::GetAlbums()
{
	return GetEntities( "Album" );
}

std::set<std::wstring> Library::GetArtistAlbums( const std::wstring& artist )
{
	return GetAlbums( artist, "Artist" );
}

std::set<std::wstring> Library::GetGenres()
{
	return GetEntities( "Genre" );
}

std::set<long> Library::GetYears()
{
	std::set<long> years;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT Year FROM Media UNION SELECT Year FROM Cues;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				const long year = static_cast<long>( sqlite3_column_int( stmt, 0 /*columnIndex*/ ) );
				if ( ( year >= MINYEAR ) && ( year <= MAXYEAR ) ) {
					years.insert( year );
				}
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return years;
}

std::set<std::wstring> Library::GetPublishers()
{
	return GetEntities( "Publisher" );
}

std::set<std::wstring> Library::GetPublisherAlbums( const std::wstring& publisher )
{
	return GetAlbums( publisher, "Publisher" );
}

std::set<std::wstring> Library::GetComposers()
{
	return GetEntities( "Composer" );
}

std::set<std::wstring> Library::GetComposerAlbums( const std::wstring& composer )
{
	return GetAlbums( composer, "Composer" );
}

std::set<std::wstring> Library::GetConductors()
{
	return GetEntities( "Conductor" );
}

std::set<std::wstring> Library::GetConductorAlbums( const std::wstring& conductor )
{
	return GetAlbums( conductor, "Conductor" );
}

MediaInfo::List Library::GetMediaByArtist( const std::wstring& artist )
{
	return GetMediaByEntity( artist, "Artist" );
}

MediaInfo::List Library::GetMediaByAlbum( const std::wstring& album )
{
	return GetMediaByEntity( album, "Album" );
}

MediaInfo::List Library::GetMediaByArtistAndAlbum( const std::wstring& artist, const std::wstring& album )
{
	return GetMediaByEntityAndAlbum( artist, album, "Artist" );
}

MediaInfo::List Library::GetMediaByGenre( const std::wstring& genre )
{
	return GetMediaByEntity( genre, "Genre" );
}

MediaInfo::List Library::GetMediaByYear( const long year )
{
	MediaInfo::List mediaList;
	if ( ( year >= MINYEAR ) && ( year <= MAXYEAR ) ) {
		sqlite3* database = m_Database.GetDatabase();
		if ( nullptr != database ) {
			const std::string query = "SELECT " + m_MediaFields + " FROM Media WHERE Year=?1 UNION SELECT " + m_CueFields + " FROM Cues WHERE Year=?1 ORDER BY Filename,CueStart COLLATE NOCASE;";
			sqlite3_stmt* stmt = nullptr;
			if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
				if ( SQLITE_OK == sqlite3_bind_int( stmt, 1 /*param*/, static_cast<int>( year ) ) ) {
					while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
						MediaInfo mediaInfo;
						ExtractMediaInfo( stmt, mediaInfo );
						mediaList.push_back( mediaInfo );
					}
				}
				sqlite3_finalize( stmt );
				stmt = nullptr;
			}
		}
	}
	return mediaList;
}

MediaInfo::List Library::GetMediaByPublisher( const std::wstring& publisher )
{
	return GetMediaByEntity( publisher, "Publisher" );
}

MediaInfo::List Library::GetMediaByPublisherAndAlbum( const std::wstring& publisher, const std::wstring& album )
{
	return GetMediaByEntityAndAlbum( publisher, album, "Publisher" );
}

MediaInfo::List Library::GetMediaByComposer( const std::wstring& composer )
{
	return GetMediaByEntity( composer, "Composer" );
}

MediaInfo::List Library::GetMediaByComposerAndAlbum( const std::wstring& composer, const std::wstring& album )
{
	return GetMediaByEntityAndAlbum( composer, album, "Composer" );
}

MediaInfo::List Library::GetMediaByConductor( const std::wstring& conductor )
{
	return GetMediaByEntity( conductor, "Conductor" );
}

MediaInfo::List Library::GetMediaByConductorAndAlbum( const std::wstring& conductor, const std::wstring& album )
{
	return GetMediaByEntityAndAlbum( conductor, album, "Conductor" );
}

MediaInfo::List Library::GetAllMedia()
{
	MediaInfo::List mediaList;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT " + m_MediaFields + " FROM Media UNION SELECT " + m_CueFields + " FROM Cues ORDER BY Filename,CueStart COLLATE NOCASE;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				MediaInfo mediaInfo;
				ExtractMediaInfo( stmt, mediaInfo );
				mediaList.push_back( mediaInfo );
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return mediaList;
}

MediaInfo::List Library::GetStreams()
{
	MediaInfo::List mediaList;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT * FROM Media WHERE Filename LIKE 'http:%' OR Filename LIKE 'https:%' OR Filename LIKE 'ftp:%' ORDER BY Filename COLLATE NOCASE;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				MediaInfo mediaInfo;
				ExtractMediaInfo( stmt, mediaInfo );
				mediaList.push_back( mediaInfo );
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return mediaList;
}

bool Library::GetArtistExists( const std::wstring& artist )
{
	return GetEntityExists( artist, "Artist" );
}

bool Library::GetAlbumExists( const std::wstring& album )
{
	return GetEntityExists( album, "Album" );
}

bool Library::GetArtistAndAlbumExists( const std::wstring& artist, const std::wstring& album )
{
	return GetEntityAndAlbumExists( artist, album, "Artist" );
}

bool Library::GetGenreExists( const std::wstring& genre )
{
	return GetEntityExists( genre, "Genre" );
}

bool Library::GetYearExists( const long year )
{
	bool exists = false;
	if ( ( year >= MINYEAR ) && ( year <= MAXYEAR ) ) {
		sqlite3* database = m_Database.GetDatabase();
		if ( nullptr != database ) {
			const std::string query = "SELECT 1 FROM Media WHERE EXISTS(SELECT 1 FROM Media WHERE Year=?1) UNION SELECT 1 FROM Cues WHERE EXISTS(SELECT 1 FROM Cues WHERE Year=?1);";
			sqlite3_stmt* stmt = nullptr;
			exists = ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) &&
				( SQLITE_OK == sqlite3_bind_int( stmt, 1 /*param*/, static_cast<int>( year ) ) ) &&
				( SQLITE_ROW == sqlite3_step( stmt ) );
			sqlite3_finalize( stmt );
		}
	}
	return exists;
}

bool Library::GetPublisherExists( const std::wstring& publisher )
{
	return GetEntityExists( publisher, "Publisher" );
}

bool Library::GetPublisherAndAlbumExists( const std::wstring& publisher, const std::wstring& album )
{
	return GetEntityAndAlbumExists( publisher, album, "Publisher" );
}

bool Library::GetComposerExists( const std::wstring& composer )
{
	return GetEntityExists( composer, "Composer" );
}

bool Library::GetComposerAndAlbumExists( const std::wstring& composer, const std::wstring& album )
{
	return GetEntityAndAlbumExists( composer, album, "Composer" );
}

bool Library::GetConductorExists( const std::wstring& conductor )
{
	return GetEntityExists( conductor, "Conductor" );
}

bool Library::GetConductorAndAlbumExists( const std::wstring& conductor, const std::wstring& album )
{
	return GetEntityAndAlbumExists( conductor, album, "Conductor" );
}

bool Library::RemoveFromLibrary( const MediaInfo& mediaInfo )
{
	bool removed = false;
	sqlite3* database = m_Database.GetDatabase();
	const std::wstring& filename = mediaInfo.GetFilename();
	if ( ( nullptr != database ) && !filename.empty() && ( MediaInfo::Source::File == mediaInfo.GetSource() ) ) {
		const std::string query = mediaInfo.GetCueStart() ? "DELETE FROM Cues WHERE Filename=?1 AND CueStart=?2 AND CueEnd=?3;" : "DELETE FROM Media WHERE Filename=?1;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			bool ok = false;
			if ( mediaInfo.GetCueStart() ) {
				ok = ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( filename ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
					( SQLITE_OK == sqlite3_bind_int64( stmt, 2 /*param*/, *mediaInfo.GetCueStart() ) ) && ( SQLITE_OK == sqlite3_bind_int64( stmt, 3 /*param*/, mediaInfo.GetCueEnd().value_or( -1 ) ) );
			} else {
				ok = ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( filename ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) );
			}
			if ( ok ) {
				// Should be a maximum of one entry.
				removed = ( SQLITE_DONE == sqlite3_step( stmt ) );
			}
			sqlite3_finalize( stmt );
		}
	}
	return removed;
}

const Library::Columns& Library::GetColumns( const MediaInfo& mediaInfo ) const
{
	const Columns& columns = ( MediaInfo::Source::CDDA == mediaInfo.GetSource() ) ? m_CDDAColumns : ( mediaInfo.GetCueStart() ? m_CueColumns : m_MediaColumns );
	return columns;
}

void Library::UpdateMediaInfoFromTags( MediaInfo& mediaInfo, const Tags& tags )
{
	for ( const auto& iter : tags ) {
		const auto tagType = iter.first;
		const std::wstring value = UTF8ToWideString( iter.second );
		switch ( tagType ) {
			case Tag::Album: {
				mediaInfo.SetAlbum( value );
				break;
			}
			case Tag::Artist: {
				mediaInfo.SetArtist( value );
				break;
			}
			case Tag::Comment: {
				mediaInfo.SetComment( value );
				break;
			}
			case Tag::Version: {
				mediaInfo.SetVersion( value );
				break;
			}
			case Tag::Genre: {
				mediaInfo.SetGenre( value );
				break;
			}
			case Tag::Title: {
				mediaInfo.SetTitle( value );
				break;
			}
			case Tag::Composer: {
				mediaInfo.SetComposer( value );
				break;
			}
			case Tag::Conductor: {
				mediaInfo.SetConductor( value );
				break;
			}
			case Tag::Publisher: {
				mediaInfo.SetPublisher( value );
				break;
			}
			case Tag::GainAlbum: {
				try {
					mediaInfo.SetGainAlbum( std::stof( iter.second ) );
				} catch ( const std::logic_error& ) {
				}
				break;
			}
			case Tag::GainTrack: {
				try {
					mediaInfo.SetGainTrack( std::stof( iter.second ) );
				} catch ( const std::logic_error& ) {
				}
				break;
			}
			case Tag::Track: {
				try {
					mediaInfo.SetTrack( std::stol( value ) );
				} catch ( const std::logic_error& ) {
				}
				break;
			}
			case Tag::Year: {
				try {
					mediaInfo.SetYear( std::stol( value ) );
				} catch ( const std::logic_error& ) {
				}
				break;
			}
			case Tag::Artwork: {
				const std::vector<BYTE> image = Base64Decode( iter.second );
				if ( !image.empty() ) {
					std::wstring artworkID = FindArtwork( image );
					if ( !artworkID.empty() ) {
						mediaInfo.SetArtworkID( artworkID );
					} else {
						artworkID = UTF8ToWideString( GenerateGUIDString() );
						if ( AddArtwork( artworkID, image ) ) {
							mediaInfo.SetArtworkID( artworkID );
						}
					}
				}
				break;
			}
			default: {
				break;
			}
		}
	}
}

std::set<std::wstring> Library::GetAllSupportedFileExtensions() const
{
	const std::set<std::wstring> fileExtensions = m_Handlers.GetAllSupportedFileExtensions();
	return fileExtensions;
}

Tags Library::GetTags( const MediaInfo& mediaInfo )
{
	Tags tags = mediaInfo;
	if ( const std::vector<BYTE> imageBytes = GetMediaArtwork( mediaInfo ); !imageBytes.empty() ) {
		if ( const std::string encodedArtwork = Base64Encode( imageBytes.data(), static_cast<int>( imageBytes.size() ) ); !encodedArtwork.empty() ) {
			tags.insert( Tags::value_type( Tag::Artwork, encodedArtwork ) );
		}
	}
	return tags;
}

bool Library::UpdateTrackGain( const MediaInfo& previousInfo, const MediaInfo& updatedInfo, const bool sendNotification )
{
	bool updated = false;
	if ( previousInfo.GetGainTrack() != updatedInfo.GetGainTrack() ) {
		sqlite3* database = m_Database.GetDatabase();
		if ( nullptr != database ) {
			std::string query;
			if ( MediaInfo::Source::CDDA == updatedInfo.GetSource() ) {
				query = "UPDATE CDDA SET GainTrack=?1 WHERE CDDB=?2 AND Track=?3;";
			} else {
				if ( updatedInfo.GetCueStart() ) {
					query = "UPDATE Cues SET GainTrack=?1 WHERE Filename=?2 AND CueStart=?3 AND CueEnd=?4;";
				} else {
					query = "UPDATE Media SET GainTrack=?1 WHERE Filename=?2;";
				}
			}
			sqlite3_stmt* stmt = nullptr;
			updated = ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) );
			if ( updated ) {
				const auto gain = updatedInfo.GetGainTrack();
				updated = gain.has_value() ? ( SQLITE_OK == sqlite3_bind_double( stmt, 1 /*param*/, gain.value() ) ) : ( SQLITE_OK == sqlite3_bind_null( stmt, 1 /*param*/ ) );
				if ( updated ) {
					if ( MediaInfo::Source::CDDA == updatedInfo.GetSource() ) {
						updated = ( ( SQLITE_OK == sqlite3_bind_int( stmt, 2 /*param*/, static_cast<int>( updatedInfo.GetCDDB() ) ) ) &&
							( SQLITE_OK == sqlite3_bind_int( stmt, 3 /*param*/, static_cast<int>( updatedInfo.GetTrack() ) ) ) );
					} else {
						if ( updatedInfo.GetCueStart() ) {
							updated = ( SQLITE_OK == sqlite3_bind_text( stmt, 2 /*param*/, WideStringToUTF8( updatedInfo.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
								( SQLITE_OK == sqlite3_bind_int64( stmt, 3 /*param*/, *updatedInfo.GetCueStart() ) ) && ( SQLITE_OK == sqlite3_bind_int64( stmt, 4 /*param*/, updatedInfo.GetCueEnd().value_or( -1 ) ) );
						} else {
							updated = ( SQLITE_OK == sqlite3_bind_text( stmt, 2 /*param*/, WideStringToUTF8( updatedInfo.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) );
						}
					}
					if ( updated ) {
						updated = ( SQLITE_DONE == sqlite3_step( stmt ) );
					}
				}
				sqlite3_finalize( stmt );
			}
		}
	}
	if ( updated && sendNotification ) {
		VUPlayer* vuplayer = VUPlayer::Get();
		if ( nullptr != vuplayer ) {
			vuplayer->OnMediaUpdated( previousInfo, updatedInfo );
		}
	}
	return updated;
}

void Library::UpdatePlayCount( const MediaInfo& previousInfo )
{
	if ( sqlite3* database = m_Database.GetDatabase(); nullptr != database ) {
		MediaInfo updatedInfo( previousInfo );
		updatedInfo.IncrementPlayCount();
		std::string query;
		if ( MediaInfo::Source::CDDA == updatedInfo.GetSource() ) {
			query = "UPDATE CDDA SET PlayCount=?1 WHERE CDDB=?2 AND Track=?3;";
		} else {
			if ( updatedInfo.GetCueStart() ) {
				query = "UPDATE Cues SET PlayCount=?1 WHERE Filename=?2 AND CueStart=?3 AND CueEnd=?4;";
			} else {
				query = "UPDATE Media SET PlayCount=?1 WHERE Filename=?2;";
			}
		}
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			const auto playCount = static_cast<int>( updatedInfo.GetPlayCount() );
			bool ok = ( SQLITE_OK == sqlite3_bind_int( stmt, 1 /*param*/, playCount ) );
			if ( ok ) {
				if ( MediaInfo::Source::CDDA == updatedInfo.GetSource() ) {
					ok = ( ( SQLITE_OK == sqlite3_bind_int( stmt, 2 /*param*/, static_cast<int>( updatedInfo.GetCDDB() ) ) ) &&
						( SQLITE_OK == sqlite3_bind_int( stmt, 3 /*param*/, static_cast<int>( updatedInfo.GetTrack() ) ) ) );
				} else {
					if ( updatedInfo.GetCueStart() ) {
						ok = ( SQLITE_OK == sqlite3_bind_text( stmt, 2 /*param*/, WideStringToUTF8( updatedInfo.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
							( SQLITE_OK == sqlite3_bind_int64( stmt, 3 /*param*/, *updatedInfo.GetCueStart() ) ) && ( SQLITE_OK == sqlite3_bind_int64( stmt, 4 /*param*/, updatedInfo.GetCueEnd().value_or( -1 ) ) );
					} else {
						ok = ( SQLITE_OK == sqlite3_bind_text( stmt, 2 /*param*/, WideStringToUTF8( updatedInfo.GetFilename() ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) );
					}
				}
				if ( ok ) {
					ok = ( SQLITE_DONE == sqlite3_step( stmt ) );
				}
			}
			sqlite3_finalize( stmt );
			if ( ok ) {
				VUPlayer* vuplayer = VUPlayer::Get();
				if ( nullptr != vuplayer ) {
					vuplayer->OnMediaUpdated( previousInfo, updatedInfo );
				}
			}
		}
	}
}

void Library::UpdateMediaInfoFromDecoder( MediaInfo& mediaInfo, const Decoder& decoder, const bool sendNotification )
{
	MediaInfo originalInfo( mediaInfo );
	GetMediaInfo( mediaInfo, true /*scanMedia*/, false /*sendNotification*/ );
	mediaInfo.SetChannels( decoder.GetChannels() );
	mediaInfo.SetBitsPerSample( decoder.GetBPS() );
	mediaInfo.SetDuration( decoder.GetDuration() );
	mediaInfo.SetSampleRate( decoder.GetSampleRate() );
	mediaInfo.SetBitrate( decoder.GetBitrate() );

	bool updated =
		( mediaInfo.GetChannels() != originalInfo.GetChannels() ) ||
		( mediaInfo.GetBitsPerSample().value_or( 0 ) != originalInfo.GetBitsPerSample().value_or( 0 ) ) ||
		( mediaInfo.GetDuration() != originalInfo.GetDuration() ) ||
		( mediaInfo.GetSampleRate() != originalInfo.GetSampleRate() ) ||
		!AreRoughlyEqual( mediaInfo.GetBitrate().value_or( 0 ), originalInfo.GetBitrate().value_or( 0 ), 0.5f );

	if ( updated ) {
		updated = UpdateMediaLibrary( mediaInfo );
		if ( updated && sendNotification ) {
			VUPlayer* vuplayer = VUPlayer::Get();
			if ( nullptr != vuplayer ) {
				vuplayer->OnMediaUpdated( originalInfo, mediaInfo );
			}
		}
	}
}

void Library::SetRecentlyWrittenTag( const std::wstring& filename )
{
	std::lock_guard<std::mutex> lock( m_TagsWrittenMutex );
	m_LastTagWriteTime = GetCurrentTimestamp();
	m_TagsWritten[ filename ] = m_LastTagWriteTime;
}

bool Library::HasRecentlyWrittenTag( const std::wstring& filename ) const
{
	constexpr long long kRecentTimeSpan = 5 /*sec*/ * 10000000ll /*100-nanosecond intervals*/;

	bool recentTagWrite = false;
	std::lock_guard<std::mutex> lock( m_TagsWrittenMutex );
	if ( !m_TagsWritten.empty() ) {
		const long long current = GetCurrentTimestamp();
		if ( ( current - m_LastTagWriteTime ) < kRecentTimeSpan ) {
			if ( const auto iter = m_TagsWritten.find( filename ); m_TagsWritten.end() != iter ) {
				const long long lastWrite = iter->second;
				recentTagWrite = ( current - lastWrite ) < kRecentTimeSpan;
			}
		} else {
			m_TagsWritten.clear();
		}
	}
	return recentTagWrite;
}

std::set<std::wstring> Library::GetEntities( const std::string& entityColumn )
{
	std::set<std::wstring> entities;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT " + entityColumn + " FROM Media UNION SELECT " + entityColumn + " FROM Cues;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
				if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, 0 /*columnIndex*/ ) ); nullptr != text ) {
					const std::wstring entity = UTF8ToWideString( text );
					if ( !entity.empty() ) {
						entities.insert( entity );
					}
				}
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return entities;
}

std::set<std::wstring> Library::GetAlbums( const std::wstring& entity, const std::string& entityColumn )
{
	std::set<std::wstring> albums;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT Album FROM Media WHERE " + entityColumn + "=?1 UNION SELECT Album FROM Cues WHERE " + entityColumn + "=?1;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			if ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( entity ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) {
				while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
					if ( const char* text = reinterpret_cast<const char*>( sqlite3_column_text( stmt, 0 /*columnIndex*/ ) ); nullptr != text ) {
						const std::wstring album = UTF8ToWideString( text );
						if ( !album.empty() ) {
							albums.insert( album );
						}
					}
				}
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return albums;
}

MediaInfo::List Library::GetMediaByEntity( const std::wstring& entity, const std::string& entityColumn )
{
	MediaInfo::List mediaList;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT " + m_MediaFields + " FROM Media WHERE " + entityColumn + "=?1 UNION SELECT " + m_CueFields + " FROM Cues WHERE " + entityColumn + "=?1 ORDER BY Filename,CueStart COLLATE NOCASE;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			if ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( entity ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) {
				while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
					MediaInfo mediaInfo;
					ExtractMediaInfo( stmt, mediaInfo );
					mediaList.push_back( mediaInfo );
				}
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return mediaList;
}

MediaInfo::List Library::GetMediaByEntityAndAlbum( const std::wstring& entity, const std::wstring& album, const std::string& entityColumn )
{
	MediaInfo::List mediaList;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT " + m_MediaFields + " FROM Media WHERE " + entityColumn + "=?1 AND Album=?2 UNION SELECT " + m_CueFields + " FROM Cues WHERE " + entityColumn + "=?1 AND Album=?2 ORDER BY Filename,CueStart COLLATE NOCASE;";
		sqlite3_stmt* stmt = nullptr;
		if ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) {
			if ( ( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( entity ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
				( SQLITE_OK == sqlite3_bind_text( stmt, 2 /*param*/, WideStringToUTF8( album ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) ) {
				while ( SQLITE_ROW == sqlite3_step( stmt ) ) {
					MediaInfo mediaInfo;
					ExtractMediaInfo( stmt, mediaInfo );
					mediaList.push_back( mediaInfo );
				}
			}
			sqlite3_finalize( stmt );
			stmt = nullptr;
		}
	}
	return mediaList;
}

bool Library::GetEntityExists( const std::wstring& entity, const std::string& entityColumn )
{
	bool exists = false;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT 1 FROM Media WHERE EXISTS(SELECT 1 FROM Media WHERE " + entityColumn + "=?1) UNION SELECT 1 FROM Cues WHERE EXISTS(SELECT 1 FROM Cues WHERE " + entityColumn + "=?1);";
		sqlite3_stmt* stmt = nullptr;
		exists = ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) &&
			( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( entity ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
			( SQLITE_ROW == sqlite3_step( stmt ) );
		sqlite3_finalize( stmt );
	}
	return exists;
}

bool Library::GetEntityAndAlbumExists( const std::wstring& entity, const std::wstring& album, const std::string& entityColumn )
{
	bool exists = false;
	sqlite3* database = m_Database.GetDatabase();
	if ( nullptr != database ) {
		const std::string query = "SELECT 1 FROM Media WHERE EXISTS(SELECT 1 FROM Media WHERE " + entityColumn + "=?1 AND Album=?2) UNION SELECT 1 FROM Cues WHERE EXISTS(SELECT 1 FROM Cues WHERE " + entityColumn + "=?1 AND Album=?2);";
		sqlite3_stmt* stmt = nullptr;
		exists = ( SQLITE_OK == sqlite3_prepare_v2( database, query.c_str(), -1 /*nByte*/, &stmt, nullptr /*tail*/ ) ) &&
			( SQLITE_OK == sqlite3_bind_text( stmt, 1 /*param*/, WideStringToUTF8( entity ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
			( SQLITE_OK == sqlite3_bind_text( stmt, 2 /*param*/, WideStringToUTF8( album ).c_str(), -1 /*strLen*/, SQLITE_TRANSIENT ) ) &&
			( SQLITE_ROW == sqlite3_step( stmt ) );
		sqlite3_finalize( stmt );
	}
	return exists;
}
