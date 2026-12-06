/* SPDX-License-Identifier: GPL-3.0-or-later */
// Records the player's telemetry to UserData\LOG\rfvita_telem_<n>.csv, one row per update,
// so the PS Vita physics can be compared against the PC game run for run, and every car's
// scoring (place on the lap, position, velocity) to rfvita_scor_<n>.csv at each scoring update.
//
// Build (32-bit, as the game; a Visual Studio x86 Native Tools prompt, in this folder):
//   cl /nologo /O2 /EHsc /LD rfvita_telemetry.cpp /Fe:rfvitaTelemetry.dll
// then copy rfvitaTelemetry.dll into the Plugins folder of the rFactor 1 installation. rf1_plugin.hpp declares the
// game's plugin interface; no SDK is needed.

#include "rf1_plugin.hpp"

#include <stdio.h>
#include <string.h>

class TelemetryLogger : public InternalsPluginV3
{
public:
    TelemetryLogger() : mFile(0), mScor(0), mTime(0.0), mRealtime(false) {}
    ~TelemetryLogger() { Close(); }

    void Destroy() { Close(); }
    PluginObjectInfo *GetInfo();
    unsigned GetPropertyCount() const { return 0; }
    PluginObjectProperty *GetProperty(const unsigned) { return 0; }
    PluginObjectProperty *GetProperty(const char *) { return 0; }

    void Shutdown() { Close(); }
    void EnterRealtime() { mRealtime = true; Open(); }
    void ExitRealtime() { mRealtime = false; Close(); }
    bool WantsTelemetryUpdates() { return true; }
    void UpdateTelemetry(const TelemInfoV2 &info);
    // The scoring of every car (about once a second), to the companion file rfvita_scor_<n>.csv of the same number: the
    // other cars' places, so that a recording tells where the recorded car runs in the traffic.
    bool WantsScoringUpdates() { return true; }
    void UpdateScoring(const ScoringInfoV2 &info);

private:
    void Open();
    void Close()
    {
        if (mFile) {
            fclose(mFile);
            mFile = 0;
        }
        if (mScor) {
            fclose(mScor);
            mScor = 0;
        }
    }

    FILE *mFile, *mScor;
    double mTime;
    bool mRealtime;
};

void TelemetryLogger::Open()
{
    char path[MAX_PATH];
    int n;
    Close();
    CreateDirectoryA("UserData\\LOG", 0);
    for (n = 0; n < 1000; n++) {
        FILE *probe;
        sprintf(path, "UserData\\LOG\\rfvita_telem_%03d.csv", n);
        probe = fopen(path, "r");
        if (!probe) break;
        fclose(probe);
    }
    mFile = fopen(path, "w");
    mTime = 0.0;
    if (!mFile) return;
    sprintf(path, "UserData\\LOG\\rfvita_scor_%03d.csv", n);
    mScor = fopen(path, "w");
    if (mScor)
        fprintf(mScor, "t,et,session,phase,slot,driver,vehicle,is_player,control,place,laps,lap_dist,path_lat,in_pits,"
                       "px,py,pz,vx,vy,vz,ox0,ox1,ox2,oy0,oy1,oy2,oz0,oz1,oz2\n");
    fprintf(mFile, "t,dt,vehicle,track,throttle,brake,steer,clutch,gear,rpm,clutch_rpm,max_rpm,fuel,"
                   "px,py,pz,vx,vy,vz,ax,ay,az,wx,wy,wz,"
                   "ox0,ox1,ox2,oy0,oy1,oy2,oz0,oz1,oz2,steer_arm");
    for (int w = 0; w < 4; w++) {
        static const char *const names[4] = {"fl", "fr", "rl", "rr"};
        const char *p = names[w];
        fprintf(mFile, ",%s_rot,%s_defl,%s_ride,%s_load,%s_lat,%s_grip,%s_brake_t,%s_press,%s_t0,%s_t1,%s_t2,%s_wear",
                p, p, p, p, p, p, p, p, p, p, p, p);
    }
    fprintf(mFile, "\n");
}

void TelemetryLogger::UpdateTelemetry(const TelemInfoV2 &info)
{
    if (!mRealtime) return;
    if (!mFile) Open();
    if (!mFile) return;
    mTime += info.mDeltaTime;
    fprintf(mFile, "%.4f,%.4f,\"%s\",\"%s\",%.4f,%.4f,%.4f,%.4f,%ld,%.1f,%.1f,%.1f,%.3f,",
            mTime, info.mDeltaTime, info.mVehicleName, info.mTrackName, info.mUnfilteredThrottle,
            info.mUnfilteredBrake, info.mUnfilteredSteering, info.mUnfilteredClutch, info.mGear, info.mEngineRPM,
            info.mClutchRPM, info.mEngineMaxRPM, info.mFuel);
    fprintf(mFile, "%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,",
            info.mPos.x, info.mPos.y, info.mPos.z, info.mLocalVel.x, info.mLocalVel.y, info.mLocalVel.z,
            info.mLocalAccel.x, info.mLocalAccel.y, info.mLocalAccel.z, info.mLocalRot.x, info.mLocalRot.y,
            info.mLocalRot.z);
    fprintf(mFile, "%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.2f",
            info.mOriX.x, info.mOriX.y, info.mOriX.z, info.mOriY.x, info.mOriY.y, info.mOriY.z,
            info.mOriZ.x, info.mOriZ.y, info.mOriZ.z, info.mSteeringArmForce);
    for (int w = 0; w < 4; w++) {
        const TelemWheelV2 &wh = info.mWheel[w];
        fprintf(mFile, ",%.4f,%.5f,%.5f,%.1f,%.1f,%.4f,%.1f,%.1f,%.1f,%.1f,%.1f,%.4f",
                wh.mRotation, wh.mSuspensionDeflection, wh.mRideHeight, wh.mTireLoad, wh.mLateralForce,
                wh.mGripFract, wh.mBrakeTemp, wh.mPressure, wh.mTemperature[0], wh.mTemperature[1],
                wh.mTemperature[2], wh.mWear);
    }
    fprintf(mFile, "\n");
}

// One row per car at each scoring update: t is the telemetry file's own clock at that moment (the two files line up on
// it), et the session's. Velocity in world axes (the local velocity turned by the orientation rows).
void TelemetryLogger::UpdateScoring(const ScoringInfoV2 &info)
{
    if (!mRealtime || !mScor || !info.mVehicle) return;
    for (long i = 0; i < info.mNumVehicles; i++) {
        const VehicleScoringInfoV2 &v = info.mVehicle[i];
        const TelemVect3 &l = v.mLocalVel;
        double wx = v.mOriX.x * l.x + v.mOriX.y * l.y + v.mOriX.z * l.z;
        double wy = v.mOriY.x * l.x + v.mOriY.y * l.y + v.mOriY.z * l.z;
        double wz = v.mOriZ.x * l.x + v.mOriZ.y * l.y + v.mOriZ.z * l.z;
        fprintf(mScor, "%.4f,%.3f,%ld,%d,%ld,\"%s\",\"%s\",%d,%d,%d,%d,%.2f,%.2f,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
                       "%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f\n",
                mTime, info.mCurrentET, info.mSession, (int)info.mGamePhase, i, v.mDriverName, v.mVehicleName,
                v.mIsPlayer ? 1 : 0, (int)v.mControl, (int)v.mPlace, (int)v.mTotalLaps, v.mLapDist, v.mPathLateral,
                v.mInPits ? 1 : 0, v.mPos.x, v.mPos.y, v.mPos.z, wx, wy, wz, v.mOriX.x, v.mOriX.y, v.mOriX.z,
                v.mOriY.x, v.mOriY.y, v.mOriY.z, v.mOriZ.x, v.mOriZ.y, v.mOriZ.z);
    }
}

class TelemetryLoggerInfo : public PluginObjectInfo
{
public:
    const char *GetName() const { return "rfvitaTelemetry"; }
    const char *GetFullName() const { return "rfvita telemetry recorder"; }
    const char *GetDesc() const { return "Records player telemetry to UserData\\LOG for the PS Vita port"; }
    unsigned GetType() const { return PO_INTERNALS; }
    const char *GetSubType() const { return "Internals"; }
    unsigned GetVersion() const { return 3; }
    void *Create() const { return new TelemetryLogger(); }
};

static TelemetryLoggerInfo g_info;

PluginObjectInfo *TelemetryLogger::GetInfo() { return &g_info; }

extern "C" __declspec(dllexport) const char *__cdecl GetPluginName() { return "rfvitaTelemetry"; }
extern "C" __declspec(dllexport) unsigned __cdecl GetPluginVersion() { return 1; }
extern "C" __declspec(dllexport) unsigned __cdecl GetPluginObjectCount() { return 1; }
extern "C" __declspec(dllexport) PluginObjectInfo *__cdecl GetPluginObjectInfo(const unsigned index)
{
    return index == 0 ? &g_info : 0;
}
