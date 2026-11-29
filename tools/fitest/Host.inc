//---------------------------------------------------------------------------
// What a host does that a synthetic clock does not: its own clock unit,
// left to the plugin to vote on; GL state left as the host had it; alpha;
// and the constructor it times out. Included by main.cpp after Organ.inc.
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// --handover: the host's clock, undeclared
//---------------------------------------------------------------------------
int runHandover( int W, int H, int perturb, bool quiet = false )
{
	//Paced at real time: the plugin votes on the host's rate against its
	//steady clock, and a harness that ran flat out would hand it a rate no
	//host has. Each instant is drawn three times, as Resolume draws one.
	const double fps   = 60.0;
	const double step  = 1.0 / fps;
	const int frames   = 20;
	const int draws    = 3;
	if( !quiet )
		std::printf( "handover: the host's clock in its own unit, NOT declared, paced at real time (%.0f fps, each instant drawn %d times); the plugin votes the unit on its steady clock and hands over, %dx%d\n",
		             fps, draws, W, H );
	struct Case
	{
		const char* what;
		double origin;   ///< the host's reading at frame 0
		double perSecond;///< host units a second
		double scale;    ///< the unit the vote should settle on
		bool organ;
	};
	const Case cases[] = {
		{ "milliseconds 100 h in (Resolume's)", 3.6e8, 1000.0, 0.001, false },
		{ "seconds 5000 s in", 5000.0, 1.0, 1.0, false },
		{ "milliseconds 100 h in, organ on", 3.6e8, 1000.0, 0.001, true },
	};
	int failures = 0;
	for( const Case& c : cases )
	{
		Session s;
		s.fps = fps;
		Knobs k;
		k.law = lamp::kSquareLaw;
		if( c.organ )
			applyOrgan( s.plugin, k, organDefaults() );
		else
			apply( s.plugin, k );
		s.plugin.SetPerturbForTest( perturb );
		if( !s.begin( W, H ) )
			return 1;
		s.upload( flat( W, H, 0.8 ) );
		Audio audio;

		int decided           = -1;
		double handover       = -1.0;
		double worstAfter     = 0.0;
		const auto t0         = std::chrono::steady_clock::now();
		for( int f = 0; f < frames; ++f )
		{
			std::this_thread::sleep_until( t0 + std::chrono::duration_cast< std::chrono::steady_clock::duration >( std::chrono::duration< double >( f * step ) ) );
			if( c.organ )
				audio.feedFrame( s.plugin.OrganForTest(), f == 0 ? -model::kNominalFrame : ( f - 1 ) * step, f * step );
			double seconds = 0.0, phase0 = 0.0;
			int n          = 0;
			for( int d = 0; d < draws; ++d )
			{
				if( !s.renderHost( c.origin + f * step * c.perSecond ) )
					return 1;
				if( d == 0 )
					s.plugin.LastFrameForTest( seconds, n, phase0 );
			}
			//The wall's frames before the hand-over are real time, which on
			//the software renderer can reach the 0.25 s clamp by themselves:
			//only the hand-over frame and those after it are held to a step.
			if( decided >= 0 )
				worstAfter = std::max( worstAfter, std::fabs( seconds - step ) );
			if( decided < 0 && s.plugin.ClockScaleForTest() != 0.0 )
			{
				decided  = f;
				handover = seconds;
			}
		}
		const double scale = s.plugin.ClockScaleForTest();
		s.end();

		failures += report( decided >= 0 && scale == c.scale, quiet, "%s: the unit voted %s (x%g) at frame %d", c.what, scale == c.scale ? "right" : "WRONG", scale, decided );
		failures += report( decided >= 0 && std::fabs( handover - step ) <= 1e-6, quiet,
		                    "%s: the hand-over frame integrated the host's own step, %.6f s (want %.6f s; a step across the two clocks is the 0.25 s clamp)", c.what, handover, step );
		failures += report( decided >= 0 && worstAfter <= 1e-6, quiet, "%s: every frame after it steps by the host's clock, off by at most %.1e s", c.what, worstAfter );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --glstate: the host's GL state, as it left it
//---------------------------------------------------------------------------
struct GLSnapshot
{
	static constexpr int kUnits = 8;
	GLint textures[ kUnits ] = {};
	GLint active = 0, program = 0, vertexArray = 0, arrayBuffer = 0, drawFramebuffer = 0, readFramebuffer = 0;
	GLint unpack = 0, pack = 0;
	GLint viewport[ 4 ] = {}, scissorBox[ 4 ] = {};
	GLint blendSrcRGB = 0, blendDstRGB = 0, blendSrcAlpha = 0, blendDstAlpha = 0, blendEqRGB = 0, blendEqAlpha = 0;
	GLfloat clear[ 4 ] = {};
	GLboolean blend = GL_FALSE, scissor = GL_FALSE, depth = GL_FALSE;

	void read()
	{
		glGetIntegerv( GL_ACTIVE_TEXTURE, &active );
		for( int u = 0; u < kUnits; ++u )
		{
			glActiveTexture( static_cast< GLenum >( GL_TEXTURE0 + u ) );
			glGetIntegerv( GL_TEXTURE_BINDING_2D, &textures[ u ] );
		}
		glActiveTexture( static_cast< GLenum >( active ) );
		glGetIntegerv( GL_CURRENT_PROGRAM, &program );
		glGetIntegerv( GL_VERTEX_ARRAY_BINDING, &vertexArray );
		glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &arrayBuffer );
		glGetIntegerv( GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer );
		glGetIntegerv( GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer );
		glGetIntegerv( GL_UNPACK_ALIGNMENT, &unpack );
		glGetIntegerv( GL_PACK_ALIGNMENT, &pack );
		glGetIntegerv( GL_VIEWPORT, viewport );
		glGetIntegerv( GL_SCISSOR_BOX, scissorBox );
		glGetIntegerv( GL_BLEND_SRC_RGB, &blendSrcRGB );
		glGetIntegerv( GL_BLEND_DST_RGB, &blendDstRGB );
		glGetIntegerv( GL_BLEND_SRC_ALPHA, &blendSrcAlpha );
		glGetIntegerv( GL_BLEND_DST_ALPHA, &blendDstAlpha );
		glGetIntegerv( GL_BLEND_EQUATION_RGB, &blendEqRGB );
		glGetIntegerv( GL_BLEND_EQUATION_ALPHA, &blendEqAlpha );
		glGetFloatv( GL_COLOR_CLEAR_VALUE, clear );
		blend   = glIsEnabled( GL_BLEND );
		scissor = glIsEnabled( GL_SCISSOR_TEST );
		depth   = glIsEnabled( GL_DEPTH_TEST );
	}

	/// What differs from `want`, named; empty when nothing does.
	std::string differences( const GLSnapshot& want ) const
	{
		std::string out;
		auto note = [ &out ]( bool same, const std::string& what ) {
			if( !same )
				out += ( out.empty() ? "" : ", " ) + what;
		};
		for( int u = 0; u < kUnits; ++u )
			note( textures[ u ] == want.textures[ u ], "unit " + std::to_string( u ) + " texture " + std::to_string( textures[ u ] ) + " for " + std::to_string( want.textures[ u ] ) );
		note( active == want.active, "active unit " + std::to_string( active - GL_TEXTURE0 ) + " for " + std::to_string( want.active - GL_TEXTURE0 ) );
		note( program == want.program, "program" );
		note( vertexArray == want.vertexArray, "vertex array" );
		note( arrayBuffer == want.arrayBuffer, "array buffer" );
		note( drawFramebuffer == want.drawFramebuffer && readFramebuffer == want.readFramebuffer, "framebuffers" );
		note( unpack == want.unpack && pack == want.pack, "pixel alignment" );
		note( std::equal( viewport, viewport + 4, want.viewport ), "viewport" );
		note( std::equal( scissorBox, scissorBox + 4, want.scissorBox ), "scissor box" );
		note( blendSrcRGB == want.blendSrcRGB && blendDstRGB == want.blendDstRGB && blendSrcAlpha == want.blendSrcAlpha && blendDstAlpha == want.blendDstAlpha, "blend function" );
		note( blendEqRGB == want.blendEqRGB && blendEqAlpha == want.blendEqAlpha, "blend equation" );
		note( std::equal( clear, clear + 4, want.clear ), "clear colour" );
		note( blend == want.blend && scissor == want.scissor && depth == want.depth, "blend/scissor/depth switches" );
		return out;
	}
};

GLuint compileHostProgram()
{
	const char* vertex   = "#version 410 core\nvoid main() { gl_Position = vec4( 0.0 ); }\n";
	const char* fragment = "#version 410 core\nout vec4 colour;\nvoid main() { colour = vec4( 1.0 ); }\n";
	const GLuint vs      = glCreateShader( GL_VERTEX_SHADER );
	const GLuint fs      = glCreateShader( GL_FRAGMENT_SHADER );
	glShaderSource( vs, 1, &vertex, nullptr );
	glShaderSource( fs, 1, &fragment, nullptr );
	glCompileShader( vs );
	glCompileShader( fs );
	const GLuint program = glCreateProgram();
	glAttachShader( program, vs );
	glAttachShader( program, fs );
	glLinkProgram( program );
	glDeleteShader( vs );
	glDeleteShader( fs );
	return program;
}

int runGLState( int W, int H, int perturb, bool quiet = false )
{
	if( !quiet )
		std::printf( "glstate: a host's GL state, dirtied before every draw, is as it left it after; and the picture is the one a default state draws, %dx%d\n", W, H );

	//What a host might have bound: a texture on every unit, another unit
	//active, its own program, vertex array and buffer, other alignments and
	//clear colour, and blend, scissor and depth on.
	GLuint hostTextures[ GLSnapshot::kUnits ] = {};
	for( GLuint& t : hostTextures )
		t = makeTexture( 1, 1, GL_RGBA8, GL_UNSIGNED_BYTE, nullptr );
	const GLuint hostProgram = compileHostProgram();
	GLuint hostVertexArray = 0, hostBuffer = 0;
	glGenVertexArrays( 1, &hostVertexArray );
	glGenBuffers( 1, &hostBuffer );

	auto dirty = [ & ]( int width, int height ) {
		for( int u = 0; u < GLSnapshot::kUnits; ++u )
		{
			glActiveTexture( static_cast< GLenum >( GL_TEXTURE0 + u ) );
			glBindTexture( GL_TEXTURE_2D, hostTextures[ u ] );
		}
		glActiveTexture( GL_TEXTURE0 + 5 );
		glUseProgram( hostProgram );
		glBindVertexArray( hostVertexArray );
		glBindBuffer( GL_ARRAY_BUFFER, hostBuffer );
		glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
		glPixelStorei( GL_PACK_ALIGNMENT, 2 );
		glClearColor( 0.1f, 0.2f, 0.3f, 0.4f );
		glEnable( GL_BLEND );
		glBlendFuncSeparate( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA );
		glBlendEquation( GL_FUNC_ADD );
		glEnable( GL_SCISSOR_TEST );
		glScissor( 0, 0, std::max( 1, width / 2 ), height );
		glEnable( GL_DEPTH_TEST );
	};
	auto clean = []() {
		for( int u = GLSnapshot::kUnits - 1; u >= 0; --u )
		{
			glActiveTexture( static_cast< GLenum >( GL_TEXTURE0 + u ) );
			glBindTexture( GL_TEXTURE_2D, 0 );
		}
		glUseProgram( 0 );
		glBindVertexArray( 0 );
		glBindBuffer( GL_ARRAY_BUFFER, 0 );
		glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
		glPixelStorei( GL_PACK_ALIGNMENT, 4 );
		glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
		glDisable( GL_BLEND );
		glBlendFunc( GL_ONE, GL_ZERO );
		glDisable( GL_SCISSOR_TEST );
		glDisable( GL_DEPTH_TEST );
	};

	//Twelve frames of the moving card, the grid changed at frame 6 (an
	//allocation frame: PassBuffer::Clear), with and without the organ and
	//its status lamp (the one pass that blends).
	const int frames = 12;
	auto run = [ & ]( bool organOn, bool dirtyHost, std::string& firstDifference, int& differing, std::vector< unsigned char >& picture ) -> bool {
		Session s;
		Knobs k;
		k.columns = 48;
		k.rows    = 27;
		OrganKnobs o = organDefaults();
		o.lamp       = true;
		if( organOn )
			applyOrgan( s.plugin, k, o );
		else
			apply( s.plugin, k );
		set( s.plugin, "Glow", 0.5f );
		set( s.plugin, "Bloom", 0.35f );
		s.plugin.SetPerturbForTest( perturb );
		s.floatOutput = false;
		if( !s.begin( W, H ) )
			return false;
		Audio audio;
		differing = 0;
		firstDifference.clear();
		for( long f = 0; f < frames; ++f )
		{
			if( f == 6 )
			{
				set( s.plugin, "Columns", 32.0f );
				set( s.plugin, "Rows", 18.0f );
			}
			s.upload( buildCard( W, H, f ) );
			if( organOn )
				audio.feedFrame( s.plugin.OrganForTest(), f == 0 ? -model::kNominalFrame : static_cast< double >( f - 1 ) / s.fps, static_cast< double >( f ) / s.fps );
			s.plugin.SetClockScaleForTest( 1.0 );
			s.plugin.SetTime( static_cast< double >( f ) / s.fps );
			glBindFramebuffer( GL_FRAMEBUFFER, s.outputFBO );
			glViewport( 0, 0, W, H );
			glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
			glClear( GL_COLOR_BUFFER_BIT );
			if( dirtyHost )
				dirty( W, H );
			GLSnapshot before, after;
			before.read();
			const bool ok = s.plugin.ProcessOpenGL( &s.process ) == FF_SUCCESS;
			after.read();
			clean();
			if( !ok )
				return false;
			const std::string d = after.differences( before );
			if( !d.empty() )
			{
				++differing;
				if( firstDifference.empty() )
					firstDifference = "frame " + std::to_string( f ) + ": " + d;
			}
		}
		picture = s.readBack();
		s.end();
		return true;
	};

	int failures = 0;
	for( bool organOn : { false, true } )
	{
		std::string firstClean, firstDirty;
		int differingClean = 0, differingDirty = 0;
		std::vector< unsigned char > pictureClean, pictureDirty;
		if( !run( organOn, false, firstClean, differingClean, pictureClean ) || !run( organOn, true, firstDirty, differingDirty, pictureDirty ) )
			return 1;
		const char* what = organOn ? "organ on, status lamp on" : "organ off";
		failures += report( differingClean == 0 && differingDirty == 0, quiet, "%s: after each of %d draws the host's state is as it left it (8 texture units, active unit, program, vertex array, buffer, framebuffers, viewport, scissor, blend, clear colour, alignments)%s%s",
		                    what, frames, firstDirty.empty() && firstClean.empty() ? "" : ": NOT -- ", !firstDirty.empty() ? firstDirty.c_str() : firstClean.c_str() );
		//Byte for byte on a GPU (measured 0). Apple's software renderer is
		//not repeatable at the last bit, so one code value is allowed: a
		//state left over (the host's blend, its half-width scissor) moves
		//most of the frame by far more.
		size_t off = 0;
		int most   = 0;
		for( size_t i = 0; i < pictureClean.size(); ++i )
		{
			const int d = std::abs( static_cast< int >( pictureClean[ i ] ) - static_cast< int >( pictureDirty[ i ] ) );
			off += d != 0 ? 1 : 0;
			most = std::max( most, d );
		}
		failures += report( most <= 1, quiet, "%s: drawn over the dirtied state, the picture is the default state's to one code value (%zu of %zu bytes differ, by at most %d)", what, off, pictureClean.size(), most );
	}

	//InitGL and DeInitGL on a host with its own state bound. Compiling the
	//six shaders and building the quad through ffglex leave the program,
	//vertex array and array buffer at 0 and the colour table's unit
	//unbound unless they are guarded too, not only ProcessOpenGL.
	{
		Session s;
		FFGLViewportStruct viewport = {};
		viewport.width              = static_cast< FFUInt32 >( W );
		viewport.height             = static_cast< FFUInt32 >( H );
		dirty( W, H );
		GLSnapshot before, afterInit, afterDeInit;
		before.read();
		const bool ok = s.plugin.InitGL( &viewport ) == FF_SUCCESS;
		afterInit.read();
		dirty( W, H );
		s.plugin.DeInitGL();
		afterDeInit.read();
		clean();
		if( !ok )
			return 1;
		const std::string init = afterInit.differences( before );
		const std::string deinit = afterDeInit.differences( before );
		failures += report( init.empty(), quiet, "InitGL on a dirtied host leaves its state as it was%s%s", init.empty() ? "" : ": NOT -- ", init.c_str() );
		failures += report( deinit.empty(), quiet, "DeInitGL on a dirtied host leaves its state as it was%s%s", deinit.empty() ? "" : ": NOT -- ", deinit.c_str() );
	}

	glDeleteTextures( GLSnapshot::kUnits, hostTextures );
	glDeleteProgram( hostProgram );
	glDeleteVertexArrays( 1, &hostVertexArray );
	glDeleteBuffers( 1, &hostBuffer );
	return failures;
}

//---------------------------------------------------------------------------
// --alpha: premultiplied in, premultiplied out
//---------------------------------------------------------------------------
int runAlpha( int W, int H, int perturb, bool quiet = false )
{
	if( !quiet )
		std::printf( "alpha: an effect's input and output are premultiplied; a keyed clip through the wall, %dx%d\n", W, H );

	//A keyed clip, premultiplied: opaque on the left third, half alpha in
	//the middle, transparent on the right (where the status lamp sits, top
	//right), its colour moving across.
	Picture keyed( static_cast< size_t >( W ) * H * 4 );
	for( int y = 0; y < H; ++y )
		for( int x = 0; x < W; ++x )
		{
			const float a = x < W / 3 ? 1.0f : x < 2 * W / 3 ? 0.5f : 0.0f;
			float* p      = &keyed[ ( static_cast< size_t >( y ) * W + x ) * 4 ];
			p[ 0 ]        = a * ( 0.2f + 0.8f * static_cast< float >( x ) / W );
			p[ 1 ]        = a * 0.6f;
			p[ 2 ]        = a * ( 0.9f - 0.6f * static_cast< float >( y ) / H );
			p[ 3 ]        = a;
		}

	struct Case
	{
		const char* what;
		bool organ;
		float mix;
	};
	const Case cases[] = {
		{ "organ off, Mix 0", false, 0.0f },
		{ "organ off, Mix 0.5", false, 0.5f },
		{ "organ off, Mix 1", false, 1.0f },
		{ "organ on with its status lamp, Mix 0", true, 0.0f },
		{ "organ on with its status lamp, Mix 0.5", true, 0.5f },
	};
	int failures = 0;
	for( const Case& c : cases )
	{
		Session s;
		Knobs k;
		k.columns = 16;
		k.rows    = 9;
		OrganKnobs o = organDefaults();
		o.lamp       = true;
		if( c.organ )
			applyOrgan( s.plugin, k, o );
		else
			apply( s.plugin, k );
		set( s.plugin, "Glow", 0.5f );
		set( s.plugin, "Bloom", 0.35f );
		set( s.plugin, "Mix", c.mix );
		s.plugin.SetPerturbForTest( perturb );
		if( !s.begin( W, H ) )
			return 1;
		s.upload( keyed );
		Audio audio;
		for( long f = 0; f < 30; ++f )
		{
			if( c.organ )
				audio.feedFrame( s.plugin.OrganForTest(), f == 0 ? -model::kNominalFrame : static_cast< double >( f - 1 ) / s.fps, static_cast< double >( f ) / s.fps );
			if( !s.renderAt( f ) )
				return 1;
		}
		std::vector< float > out( static_cast< size_t >( W ) * H * 4 );
		glBindFramebuffer( GL_FRAMEBUFFER, s.outputFBO );
		glPixelStorei( GL_PACK_ALIGNMENT, 1 );
		glReadPixels( 0, 0, W, H, GL_RGBA, GL_FLOAT, out.data() );
		s.end();
		const std::vector< float > in = flipRows( keyed, W, H );//GL rows, bottom first

		//Premultiplied: no channel above its alpha. The worst excess, and
		//where it is.
		double worstExcess = 0.0, worstAlpha = 0.0, worstDry = 0.0;
		int at[ 2 ] = { -1, -1 }, atAlpha[ 2 ] = { -1, -1 };
		for( int y = 0; y < H; ++y )
			for( int x = 0; x < W; ++x )
			{
				const size_t i = ( static_cast< size_t >( y ) * W + x ) * 4;
				const double a = out[ i + 3 ];
				const double excess = std::max( { out[ i ], out[ i + 1 ], out[ i + 2 ] } ) - a;
				if( excess > worstExcess )
				{
					worstExcess = excess;
					at[ 0 ] = x, at[ 1 ] = y;
				}
				//Alpha is mix( source, 1, Mix ), the wall opaque.
				const double offAlpha = std::fabs( a - ( ( 1.0 - c.mix ) * in[ i + 3 ] + c.mix ) );
				if( offAlpha > worstAlpha )
				{
					worstAlpha  = offAlpha;
					atAlpha[ 0 ] = x, atAlpha[ 1 ] = y;
				}
				for( int ch = 0; ch < 4; ++ch )
					worstDry = std::max( worstDry, static_cast< double >( std::fabs( out[ i + static_cast< size_t >( ch ) ] - in[ i + static_cast< size_t >( ch ) ] ) ) );
			}
		//Alpha and the dry clip to 1e-3, a quarter of an 8-bit code value:
		//0 on a GPU, but Apple's software renderer interpolates the quad's
		//coordinates a hair off the texel centres, so at the clip's alpha
		//edges (x 212 | 213 at 320 wide) its bilinear fetch takes 6e-4 of
		//the neighbour. A wrong alpha is off by a half or more.
		constexpr double kTolerance = 1e-3;
		failures += report( worstExcess <= 1e-6, quiet, "%s: every pixel is premultiplied, no channel above its alpha: worst excess %.2e%s", c.what, worstExcess,
		                    worstExcess > 1e-6 ? ( " at (" + std::to_string( at[ 0 ] ) + ", " + std::to_string( at[ 1 ] ) + ")" ).c_str() : "" );
		if( !c.organ )
		{
			failures += report( worstAlpha <= kTolerance, quiet, "%s: alpha is mix( the clip's, 1, Mix ), the wall opaque: worst off %.2e%s", c.what, worstAlpha,
			                    worstAlpha > 0.0 ? ( " at (" + std::to_string( atAlpha[ 0 ] ) + ", " + std::to_string( atAlpha[ 1 ] ) + ")" ).c_str() : "" );
			if( c.mix == 0.0f )
				failures += report( worstDry <= kTolerance, quiet, "%s: the clip comes through untouched, alpha and all: worst off %.2e", c.what, worstDry );
		}
	}
	return failures;
}

//---------------------------------------------------------------------------
// --construct: a constructor takes microseconds and touches no disk
//
// Arena 7.29 builds a new instance on one thread while it deinitialises the
// plugin on another, and the SDK's instantiateGL reads its prototype again
// AFTER the plugin constructor returns: a slow constructor is the window
// the prototype is deleted in (16 ms crashed Arena on every preset load in
// a sibling). The first constructor in a process set up the log through
// `std::system( "mkdir -p '...'" )`: a shell forked out of the host, and a
// quote in the folder's name ended the command, so no log was ever made.
// Runs alone, before anything else in the process constructs a Filament.
//---------------------------------------------------------------------------
int runConstruct()
{
	using clock                         = std::chrono::steady_clock;
	constexpr double kLimitMicroseconds = 1000.0;
	std::printf( "construct: the first constructor in the process and 50 more, the log folder pointed somewhere new\n" );

	char pattern[] = "/tmp/fitest-construct.XXXXXX";
	if( mkdtemp( pattern ) == nullptr )
	{
		std::printf( "   FAIL could not make a temporary folder\n" );
		return 1;
	}
	const std::string root  = pattern;
	const std::string plain = root + "/plain/filament";
	setenv( "FILAMENT_LOG_DIR", plain.c_str(), 1 );

	double first = 0.0, worst = 0.0;
	for( int i = 0; i < 51; ++i )
	{
		const auto start = clock::now();
		Filament* plugin = new Filament();
		const auto end   = clock::now();
		delete plugin;
		const double us = std::chrono::duration< double, std::micro >( end - start ).count();
		if( i == 0 )
			first = us;
		worst = std::max( worst, us );
	}
	struct stat info {};
	const bool touched = ::stat( ( root + "/plain" ).c_str(), &info ) == 0;

	//The first line logged makes the folder, wherever it is by then, a
	//quote in its name and all.
	const std::string quoted = root + "/it's here/filament";
	setenv( "FILAMENT_LOG_DIR", quoted.c_str(), 1 );
	filament::diag::info( "fitest --construct: the first line" );
	std::string text;
	{
		std::ifstream file( filament::diag::logPath() );
		std::stringstream buffer;
		buffer << file.rdbuf();
		text = buffer.str();
	}
	const bool logged = filament::diag::logPath().rfind( quoted, 0 ) == 0 && text.find( "plugin loaded build=" ) != std::string::npos
	                    && text.find( "fitest --construct: the first line" ) != std::string::npos;
	unsetenv( "FILAMENT_LOG_DIR" );
	std::error_code ignored;
	std::filesystem::remove_all( root, ignored );

	int failures = 0;
	failures += report( worst < kLimitMicroseconds, false, "the first constructor %.1f us, the slowest of 51 %.1f us (limit %.0f us)", first, worst, kLimitMicroseconds );
	failures += report( !touched, false, "51 constructors made nothing on disk (the log folder %s)", touched ? "WAS MADE" : "is not there" );
	failures += report( logged, false, "the first line logged makes the folder, with a quote in its name, and opens with the plugin's build%s", logged ? "" : ": NO LOG" );
	return failures;
}
