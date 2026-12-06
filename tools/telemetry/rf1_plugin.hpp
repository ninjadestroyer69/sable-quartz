/* SPDX-License-Identifier: GPL-3.0-or-later */
// rFactor 1's plugin interface, as far as the telemetry recorder (rfvita_telemetry.cpp) uses it.
//
// Written for Open-rFactor in place of the plugin SDK's headers, which are not free to redistribute: it declares the
// same binary interface (the DLL's exports, the plugin objects' virtual functions in the order the game calls them, the
// records' layout) in our own words. Only the members the recorder reads have a name; the rest of each record is a
// reserved span of the size the game fills, so that every named member sits at the game's offset. The checks at the
// end hold those offsets; the game is a 32-bit Windows program, so the plugin is built for x86 with MSVC (its C++ ABI
// is the game's: the objects' tables of virtual functions are read by the game).
//
// How the game uses a plugin: at its start it loads every DLL of its Plugins folder and calls the four exports below
// (__cdecl, C names). GetPluginObjectInfo(i) gives one object's info; the game reads its type and version, calls
// Create() and drives the object through its virtual functions: an internals plugin of version 3 gets the telemetry
// of the player's car at each physics update (UpdateTelemetry) and every car's scoring about once a second
// (UpdateScoring), when it says it wants them.
#ifndef RF1_PLUGIN_HPP
#define RF1_PLUGIN_HPP

#include <windows.h>

// ---- exports of a plugin DLL (each extern "C" __declspec(dllexport), __cdecl) ----
//   const char *GetPluginName();                           the DLL's name
//   unsigned GetPluginVersion();                           the DLL's own version
//   unsigned GetPluginObjectCount();                       how many objects it offers
//   PluginObjectInfo *GetPluginObjectInfo(unsigned index); the info of object `index`

// The type an object's info gives for an internals plugin (telemetry, scoring, graphics and hardware hooks).
enum { PO_INTERNALS = 9 };

// A setting a plugin object could show in the game's menus: unused (the recorder has none).
struct PluginObjectProperty;

class PluginObjectInfo;

// Every plugin object: destroyed by the game through Destroy(); its info; its settings (none here).
class PluginObject
{
public:
    PluginObject() {}
    virtual ~PluginObject() {}
    virtual void Destroy() = 0;
    virtual PluginObjectInfo *GetInfo() = 0;
    virtual unsigned GetPropertyCount() const = 0;
    virtual PluginObjectProperty *GetProperty(const unsigned index) = 0;
    virtual PluginObjectProperty *GetProperty(const char *name) = 0;
};

// What the game reads of an object before it makes one: names, type (PO_INTERNALS), subtype, the interface's version
// (3: InternalsPluginV3 below), and Create(), which returns the new object.
class PluginObjectInfo
{
public:
    virtual ~PluginObjectInfo() {}
    virtual const char *GetName() const = 0;
    virtual const char *GetFullName() const = 0;
    virtual const char *GetDesc() const = 0;
    virtual unsigned GetType() const = 0;
    virtual const char *GetSubType() const = 0;
    virtual unsigned GetVersion() const = 0;
    virtual void *Create() const = 0;
};

// ---- the records the game passes ----

// A vector of three floats. World: left-handed, +y up. A car's own axes: +x to the driver's left, +y up through the
// roof, +z out of the back; its rotations: +x pitches up, +y yaws right, +z rolls right.
struct TelemVect3
{
    float x, y, z;
};

// One wheel's telemetry (TelemInfoV2::mWheel: front left, front right, rear left, rear right). 100 bytes.
struct TelemWheelV2
{
    float mRotation;             // rad/s
    float mSuspensionDeflection; // m
    float mRideHeight;           // m
    float mTireLoad;             // N
    float mLateralForce;         // N
    float mGripFract;            // the share of the contact patch that slides, 0 to 1
    float mBrakeTemp;            // degrees Celsius
    float mPressure;             // kPa
    float mTemperature[3];       // degrees Celsius: the tread's left, centre and right
    float mWear;                 // 0 to 1 of the maximum
    // the surface under the wheel (its material's name and kind), whether the tyre is flat or the wheel gone, then
    // spare bytes
    unsigned char reserved[52];
};

// The player's car at each physics update (UpdateTelemetry, version 3). 780 bytes.
struct TelemInfoV2
{
    float mDeltaTime;            // s since the previous update
    unsigned char reserved_lap[8];      // the lap's number and the time it started
    char mVehicleName[64];
    char mTrackName[64];
    TelemVect3 mPos;             // m, world
    TelemVect3 mLocalVel;        // m/s, the car's axes
    TelemVect3 mLocalAccel;      // m/s^2, the car's axes
    TelemVect3 mOriX;            // the orientation's rows: a vector of the car's axes dotted with mOriX gives its world
    TelemVect3 mOriY;            // x, with mOriY its world y, with mOriZ its world z
    TelemVect3 mOriZ;
    TelemVect3 mLocalRot;        // rad/s, the car's axes
    unsigned char reserved_rot[12];     // the rotation's acceleration
    long mGear;                  // -1 reverse, 0 neutral, 1 and up the forward gears
    float mEngineRPM;
    unsigned char reserved_temps[8];    // the water's and the oil's temperature
    float mClutchRPM;
    float mUnfilteredThrottle;   // the driver's pedals and wheel before any filter: 0 to 1
    float mUnfilteredBrake;      // 0 to 1
    float mUnfilteredSteering;   // -1 (left) to 1 (right)
    float mUnfilteredClutch;     // 0 to 1
    float mSteeringArmForce;     // N, on the steering arms
    float mFuel;                 // litres
    float mEngineMaxRPM;         // the rev limit
    // the stops planned, the overheating and detached-part flags, the dents at eight places, the last impact's time,
    // strength and place, then spare bytes
    unsigned char reserved_state[96];
    TelemWheelV2 mWheel[4];
};

// One car's scoring (ScoringInfoV2::mVehicle). 428 bytes.
struct VehicleScoringInfoV2
{
    char mDriverName[32];
    char mVehicleName[64];
    short mTotalLaps;            // laps completed
    unsigned char reserved_sector[2];   // the sector it is in, its finishing state
    float mLapDist;              // m around the lap
    float mPathLateral;          // m from the track's rough centre line
    // the track's edge on that side, the best, last and current sector and lap times, the stops made, the penalties
    unsigned char reserved_times[40];
    bool mIsPlayer;
    signed char mControl;        // -1 nobody, 0 the local player, 1 the local AI, 2 a remote car, 3 a replay
    bool mInPits;                // between the pit lane's entry and exit
    unsigned char mPlace;        // 1 for the leader
    // its class, the gaps to the car ahead and to the leader (time and laps), the time its lap started
    unsigned char reserved_gaps[52];
    TelemVect3 mPos;             // m, world
    TelemVect3 mLocalVel;        // m/s, the car's axes
    unsigned char reserved_accel[12];   // its acceleration
    TelemVect3 mOriX;            // the orientation's rows, as TelemInfoV2's
    TelemVect3 mOriY;
    TelemVect3 mOriZ;
    // its rotation and rotation's acceleration, then spare bytes
    unsigned char reserved_end[152];
};

// The session's scoring, about once a second (UpdateScoring, version 3). 492 bytes.
struct ScoringInfoV2
{
    char mTrackName[64];
    long mSession;               // the session's number
    float mCurrentET;            // s, the session's clock
    // the session's end time and laps, the lap's length, the results' text since the last update
    unsigned char reserved_session[16];
    long mNumVehicles;           // the entries of mVehicle
    // 0 before the session, 1 reconnaissance laps, 2 grid walk, 3 formation lap, 4 the start lights' countdown,
    // 5 green flag, 6 full-course yellow or safety car, 7 session stopped, 8 session over
    unsigned char mGamePhase;
    // the yellow flags, the start lights, whether the cars are on the track, the player's name and file, the weather
    // (clouds, rain, temperatures, wind, wetness), then spare bytes
    unsigned char reserved_state[395];
    VehicleScoringInfoV2 *mVehicle;
};

// Records the recorder never reads: only referred to by the virtual functions below.
struct TelemInfo;
struct GraphicsInfo;
struct GraphicsInfoV2;
struct ScoringInfo;
struct CommentaryRequestInfo;

// ---- the internals plugin, versions 1 to 3 ----
// The game calls these through the object's table of virtual functions: their number and order are the interface.
// Each has an empty default, so that a plugin overrides only what it uses.

class InternalsPlugin : public PluginObject   // version 1
{
public:
    InternalsPlugin() {}
    virtual ~InternalsPlugin() {}
    virtual void Startup() {}                  // the game starts
    virtual void Shutdown() {}                 // the game ends
    virtual void EnterRealtime() {}            // the player is put in the car (driving)
    virtual void ExitRealtime() {}             // back to the monitor
    virtual bool WantsTelemetryUpdates() { return false; }
    virtual void UpdateTelemetry(const TelemInfo &) {}
    virtual bool WantsGraphicsUpdates() { return false; }
    virtual void UpdateGraphics(const GraphicsInfo &) {}
    virtual bool HasHardwareInputs() { return false; }
    virtual void UpdateHardware(const float) {}
    virtual void EnableHardware() {}
    virtual void DisableHardware() {}
    // a hardware control the plugin takes over (true and the value set) or leaves (false)
    virtual bool CheckHWControl(const char *const, float &) { return false; }
    // the steering force computed by the plugin (true and the value set) or the game's (false)
    virtual bool ForceFeedback(float &) { return false; }
};

class InternalsPluginV2 : public InternalsPlugin   // version 2: the scoring
{
public:
    virtual bool WantsScoringUpdates() { return false; }
    virtual void UpdateScoring(const ScoringInfo &) {}
};

class InternalsPluginV3 : public InternalsPluginV2   // version 3: sessions and the V2 records
{
public:
    virtual void StartSession() {}
    virtual void EndSession() {}
    virtual void UpdateTelemetry(const TelemInfoV2 &) {}
    virtual void UpdateGraphics(const GraphicsInfoV2 &) {}
    virtual void UpdateScoring(const ScoringInfoV2 &) {}
    // a commentary event the plugin asks for (true and the record filled)
    virtual bool RequestCommentary(CommentaryRequestInfo &) { return false; }
};

// ---- the layout's checks (x86) ----
#include <stddef.h>
static_assert(sizeof(void *) == 4, "rFactor 1 is a 32-bit program: build the plugin for x86");
static_assert(sizeof(long) == 4, "a long of the interface is 32 bits");
static_assert(sizeof(TelemVect3) == 12, "TelemVect3");
static_assert(sizeof(TelemWheelV2) == 100 && offsetof(TelemWheelV2, mWear) == 44, "TelemWheelV2");
static_assert(offsetof(TelemInfoV2, mVehicleName) == 12 && offsetof(TelemInfoV2, mTrackName) == 76 &&
              offsetof(TelemInfoV2, mPos) == 140 && offsetof(TelemInfoV2, mLocalRot) == 212 &&
              offsetof(TelemInfoV2, mGear) == 236 && offsetof(TelemInfoV2, mClutchRPM) == 252 &&
              offsetof(TelemInfoV2, mUnfilteredThrottle) == 256 && offsetof(TelemInfoV2, mSteeringArmForce) == 272 &&
              offsetof(TelemInfoV2, mFuel) == 276 && offsetof(TelemInfoV2, mEngineMaxRPM) == 280 &&
              offsetof(TelemInfoV2, mWheel) == 380 && sizeof(TelemInfoV2) == 780, "TelemInfoV2");
static_assert(offsetof(VehicleScoringInfoV2, mTotalLaps) == 96 && offsetof(VehicleScoringInfoV2, mLapDist) == 100 &&
              offsetof(VehicleScoringInfoV2, mIsPlayer) == 148 && offsetof(VehicleScoringInfoV2, mPlace) == 151 &&
              offsetof(VehicleScoringInfoV2, mPos) == 204 && offsetof(VehicleScoringInfoV2, mOriX) == 240 &&
              sizeof(VehicleScoringInfoV2) == 428, "VehicleScoringInfoV2");
static_assert(offsetof(ScoringInfoV2, mSession) == 64 && offsetof(ScoringInfoV2, mCurrentET) == 68 &&
              offsetof(ScoringInfoV2, mNumVehicles) == 88 && offsetof(ScoringInfoV2, mGamePhase) == 92 &&
              offsetof(ScoringInfoV2, mVehicle) == 488 && sizeof(ScoringInfoV2) == 492, "ScoringInfoV2");

#endif
