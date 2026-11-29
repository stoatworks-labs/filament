#include "Diag.h"

#include <cstdlib>
#include <ctime>
#include <fstream>
#include <mutex>

#if defined( _WIN32 )
	#include <windows.h>
#else
	#include <sys/stat.h>
#endif

namespace filament::diag
{
namespace
{
constexpr const char* kAppName = "filament";

std::mutex g_mutex;
std::string g_path;
bool g_ready  = false;///< init() has run: lines are wanted
bool g_opened = false;///< the folder is made and the path is set

std::string environmentVariable( const char* name )
{
	const char* value = std::getenv( name );
	return value ? std::string( value ) : std::string();
}

std::string homeDirectory()
{
#if defined( _WIN32 )
	std::string local = environmentVariable( "LOCALAPPDATA" );
	if( !local.empty() )
		return local;
	return environmentVariable( "USERPROFILE" );
#else
	return environmentVariable( "HOME" );
#endif
}

/// Same locations the rest of the fleet uses, so one folder holds everything.
std::string logDirectory()
{
	const std::string override_ = environmentVariable( "FILAMENT_LOG_DIR" );
	if( !override_.empty() )
		return override_;

	const std::string home = homeDirectory();
#if defined( _WIN32 )
	return home + "\\" + kAppName + "\\logs";
#elif defined( __APPLE__ )
	return home + "/Library/Logs/" + kAppName;
#else
	const std::string state = environmentVariable( "XDG_STATE_HOME" );
	return ( state.empty() ? home + "/.local/state" : state ) + "/" + kAppName + "/logs";
#endif
}

void createDirectories( const std::string& path )
{
#if defined( _WIN32 )
	std::string partial;
	for( char c : path )
	{
		partial += c;
		if( c == '\\' || c == '/' )
			CreateDirectoryA( partial.c_str(), nullptr );
	}
	CreateDirectoryA( path.c_str(), nullptr );
#else
	//mkdir(2) one component at a time, not `mkdir -p` through std::system:
	//that forked a shell out of the host's process from the plugin's
	//constructor (milliseconds, while Arena 7.29 may be deleting the SDK's
	//prototype on another thread), and a quote in the home folder's name
	//ended the command early, so the log was never made.
	for( size_t i = 1; i <= path.size(); ++i )
		if( i == path.size() || path[ i ] == '/' )
			(void)::mkdir( path.substr( 0, i ).c_str(), 0755 );
#endif
}

std::string timestamp( const char* format )
{
	const std::time_t now = std::time( nullptr );
	std::tm local {};
#if defined( _WIN32 )
	localtime_s( &local, &now );
#else
	localtime_r( &now, &local );
#endif
	char buffer[ 64 ] {};
	std::strftime( buffer, sizeof( buffer ), format, &local );
	return buffer;
}

/// The folder and the file's name, on the first line logged: never in the
/// constructor, which must not touch the disk. Called with g_mutex held.
void openLog()
{
	const std::string directory = logDirectory();
	createDirectories( directory );
#if defined( _WIN32 )
	g_path = directory + "\\" + kAppName + "." + timestamp( "%Y-%m-%d" ) + ".log";
#else
	g_path = directory + "/" + kAppName + "." + timestamp( "%Y-%m-%d" ) + ".log";
#endif
	g_opened = true;
}

void append( const char* level, const std::string& message )
{
	// Opened and closed per line rather than held open. An effect logs a
	// handful of lines per session, and a plugin holding a file handle open
	// for the life of the host is a worse trade than the open() cost. It also
	// means nothing is buffered when the host exits.
	std::ofstream file( g_path, std::ios::app );
	if( !file )
		return;
	file << timestamp( "%Y-%m-%dT%H:%M:%S" ) << " " << level << " " << kAppName << ": " << message
		 << std::endl;
}

void write( const char* level, const std::string& message )
{
	std::lock_guard<std::mutex> lock( g_mutex );
	if( !g_ready )
		return;
	if( !g_opened )
	{
		openLog();
		append( "INFO ", std::string( "plugin loaded build=" ) + __DATE__ + " " + __TIME__ );
	}
	append( level, message );
}
} // namespace

void init()
{
	// Nothing on disk: the constructor calls this, and a constructor must take
	// microseconds. The folder is made, and "plugin loaded" written, ahead of
	// the first line anything logs (InitGL's GL strings). `fitest --construct`.
	std::lock_guard<std::mutex> lock( g_mutex );
	g_ready = true;
}

void info( const std::string& message )
{
	write( "INFO ", message );
}

void warn( const std::string& message )
{
	write( "WARN ", message );
}

void error( const std::string& message )
{
	write( "ERROR", message );
}

std::string logPath()
{
	std::lock_guard<std::mutex> lock( g_mutex );
	return g_opened ? g_path : std::string();
}

} // namespace filament::diag
