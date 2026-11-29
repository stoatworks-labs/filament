#pragma once

#include "Lamp.h"
#include "Model.h"
#include "Organ.h"
#include "PassBuffer.h"
#include "StoatworksAboutParams.h"

#include <FFGLSDK.h>

#include <memory>
#include <string>

/**
	Filament -- the picture on a wall of incandescent bulbs, as an FFGL effect.

	**The one idea.** A bulb is a tungsten wire heated by current, not an LED
	with a slow fade. Its light is its temperature, and its temperature
	follows C dT/dt = V^2 / R( T ) - e s A ( T^4 - T0^4 ) - k ( T - T0 ). Point
	a matrix of them at the clip, each bulb's dimmer set by its cell, and the
	warm fades, the lag, the inrush and the mains flicker all fall out.

	**Six passes**, in `Shaders.h`, five of them at one texel per bulb. The
	ODE runs on the GPU in RK4 substeps sized to the mains waveform and the
	lamp's stiffness (Lamp.h). Time is frame-relative: the frame's seconds and
	the mains phase at its start are reduced in double here, and nothing
	absolute crosses into GLSL. The temperatures live at the grid's raster,
	so an output resize never touches them, and a grid change carries them
	across. See AGENTS.md for the traps.
*/
class Filament : public CFFGLPlugin
{
public:
	Filament();

	//CFFGLPlugin
	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	FFResult SetTime( double time ) override;

	char* GetTextParameter( unsigned int index ) override;

	/// Declared only so the About line can accept its own default.
	/// instantiateGL pushes every declared default back through the setters
	/// and deletes the whole instance if one fails, and CFFGLPlugin's
	/// SetTextParameter is a stub that returns exactly that failure.
	FFResult SetTextParameter( unsigned int index, const char* value ) override;

	/// Closer than this to the last frame's host time is the same instant
	/// drawn again, not a new frame: Resolume draws one instant for the
	/// preview, the output and a thumbnail, with SetTime handing over the same
	/// time each draw. A tenth of a millisecond is 10,000 fps. The fleet's
	/// guard uses half a millisecond (2000 fps); this one is finer because
	/// fitest's physics checks run the filament at 2400 fps, whose frames
	/// are 0.42 ms apart. A repeat from Resolume is exactly 0.
	static constexpr double kRepeatSeconds = 0.0001;
	/// More repeats in a row than any host draws one instant for. Past this
	/// the host's clock has stopped, and every draw counts as a frame again
	/// (a frame of no length), as it did before repeats were detected.
	static constexpr int kMaxRepeats = 8;

	/// Clock test hook: the harness DECLARES its unit rather than leaving the
	/// voting to infer one.
	void SetClockScaleForTest( double scale );
	/// The unit the clock settled on: 0 while voting, then 1.0 or 0.001.
	double ClockScaleForTest() const { return clockScale; }

	/// Negative-control hooks, a bitmask of `lamp::Perturb`. Always 0 in the
	/// plugin; each bit perturbs the model so a check can be shown to fail.
	void SetPerturbForTest( int bits );

	/// Probe hook: `model::Probe`. The output pass writes raw floats.
	void SetProbeForTest( int probe );

	/// What the last frame integrated: the seconds, the substeps, and the
	/// mains phase (in cycles, fractional) at its start. The harness's
	/// reference integration runs the same schedule in double.
	void LastFrameForTest( double& seconds, int& substeps, double& phase0 ) const;

	/// Bytes of GPU state held across frames: the temperatures (two, ping-
	/// ponged), the drive, the light and the bloom, colour textures only.
	size_t StateBytesForTest() const;

	/// The colour organ, for the harness: feeding, forcing, recording.
	filament::organ::Organ& OrganForTest() { return *organ; }

	/// Everything the operator can reach, in the order Resolume shows them.
	enum ParamID : FFUInt32
	{
		//Wall
		PT_COLUMNS,
		PT_ROWS,
		PT_GAP,
		PT_PIXEL_MODE,
		PT_GLASS,
		PT_GELS,

		//Bulb
		PT_WATTAGE,
		PT_DIMMER,
		PT_MAINS,
		PT_AMBIENT,

		//Look
		PT_GLOW,
		PT_BLOOM,
		PT_EXPOSURE,
		PT_MIX,

		//About. FFGL has no window, so the name, the version and the links are
		//parameters the host draws. Where v0.1.0 put them, so no saved
		//composition's ids shift.
		PT_ABOUT_FIRST,
		PT_ABOUT_END = PT_ABOUT_FIRST + stoatworks::about::kParamCount,

		//The colour organ (Organ.h). Appended after About, never renumbered:
		//v0.1.0's ids are 0 .. PT_ABOUT_END - 1 and stay where they are.
		PT_ORGAN = PT_ABOUT_END,
		PT_CROSSOVER_LOW,
		PT_CROSSOVER_HIGH,
		PT_BASS_GAIN,
		PT_MID_GAIN,
		PT_TREBLE_GAIN,
		PT_BASS_GEL,
		PT_MID_GEL,
		PT_TREBLE_GEL,
		PT_AUDIO_INPUT,
		PT_RESCAN,
		PT_STATUS_LAMP,

		PT_COUNT
	};

private:
	/// The host's clock in seconds, whatever unit it arrived in.
	double nowSeconds();

	void setFilamentUniforms( ffglex::FFGLShader& shader, int law, double ambient );

	/// The organ's GL side, built on the first frame it is on. False if a
	/// shader would not compile: the organ then stays off, and says so once.
	bool ensureOrgan();
	void releaseOrgan();
	/// The device menu to the host; `raise` tells it the elements changed.
	void publishOrganMenu( bool raise );
	void drawStatusLamp( const GLint viewport[ 4 ], double now );

	ffglex::FFGLShader driveShader;
	ffglex::FFGLShader thermalShader;
	ffglex::FFGLShader fillShader;
	ffglex::FFGLShader regridShader;
	ffglex::FFGLShader blurShader;
	ffglex::FFGLShader outputShader;
	ffglex::FFGLScreenQuad quad;

	filament::PassBuffer state[ 2 ]; ///< temperatures, ping-ponged
	int current = 0;                 ///< which of `state` holds the latest
	filament::PassBuffer drive;
	filament::PassBuffer light;      ///< shutter-averaged light per bulb
	filament::PassBuffer bloomX;
	filament::PassBuffer bloomY;
	GLuint planckTexture = 0;

	//--- the colour organ: nothing here exists until it is first on ---------
	std::unique_ptr< filament::organ::Organ > organ;
	ffglex::FFGLShader organShader;
	ffglex::FFGLShader lampShader;
	filament::PassBuffer ramp[ 2 ];  ///< each channel's ramp, ping-ponged
	int rampCurrent      = 0;
	bool rampFresh       = true;     ///< cleared to "no half-cycle" before first use
	GLuint gelTexture     = 0;
	GLuint controlTexture = 0;
	bool organReady  = false;
	bool organFailed = false;
	int organMenuShown = -1;
	bool rescanHeld    = false;

	filament::lamp::Lamp lamp;
	std::string lampKey;
	double stiffness = 0.0;

	int lastWidth  = 0;
	int lastHeight = 0;

	double frameSeconds = 0.0;
	int frameSubsteps   = 0;
	double framePhase0  = 0.0;

	//--- the clock (readout's unit voting) -----------------------------------
	bool hostTimeSeen   = false;
	double clockScale   = 0.0;///< 0 until decided; then 1.0 or 0.001
	double wallStart    = -1.0;
	double lastWallTime = -1.0;
	double lastRawTime  = -1.0;
	int secondsVotes    = 0;
	int millisVotes     = 0;
	double lastNow      = -1.0;
	int clockFrames     = 0;
	/// Host clock seconds minus the host's reading, from the frame the unit
	/// was settled on: the clock carries on from the wall's, by the host's
	/// own step, instead of jumping to the host's origin. 0 when the unit
	/// was known from the first frame.
	double clockOffset  = 0.0;
	double lastClock    = -1.0;///< what nowSeconds last returned

	//--- repeats (kRepeatSeconds) --------------------------------------------
	double lastHostTime = -1.0;///< the raw host time of the last frame drawn as a frame
	int repeatRun       = 0;
	bool lastOrganOn    = false;///< what the last frame drawn as a frame ran

	int perturb = 0;
	int probe   = 0;

	/// Zero-initialised: the About block's ids are never stored to, so
	/// without this GetFloatParameter hands the host whatever was on the
	/// stack for them.
	float params[ PT_COUNT ] = {};

	/// GetTextParameter hands the host a bare pointer, so the string has to
	/// outlive the call.
	std::string aboutText;
};
