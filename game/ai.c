/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ai.h"

#include "apps.h"
#include "common.h"
#include "fsutil.h"
#include "gamerand.h"
#include "garage.h"
#include "loadbar.h"
#include "objects.h"
#include "particles.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "results.h"
#include "rfm.h"
#include "settings.h"
#include "simthread.h"
#include "spin.h"
#include "track.h"
#include "vehrefs.h"
#include "vfx.h"
#include "water.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "simmath.h" /* last: the C library's transcendental functions are poisoned after it */

/* The simulation's evaluation at 53 bits on the PC, its exact and transcendental functions on the value as evaluated
   (simeval.h, PORT_AI_FLOAT_EVAL). */
#include "simeval.h"

/* The session's tables hold g_cap AI cars (ai_capacity: the game's 103 at most, the port's ~Max Opponents on the
   console; spec_nombre_adversaires): AI index 0 .. g_cap - 1, then PL_ID the player in the opponent tables (an
   opponent's id, a car followed or drafted), then the safety car's bot SC_I. Set when ai_start makes the tables. */
static int g_cap;
#define PL_ID g_cap
#define SC_I (g_cap + 1)

enum { ST_GRID, ST_GARAGE, ST_PIT, ST_STOP, ST_TRACK };

/* What a car remembers about one opponent (AI index, or PL_ID for the player). */
typedef struct Opp {
    int act;         /* 0 none, 1 pass on the high side, 2 pass on the low side, 5 behind, 16 follow */
    float act_until; /* the decision holds until then; < 0 = decide again */
    int beside;      /* seen alongside */
    float tight;     /* clock that runs ahead while slowing behind it */
    float adv;       /* accumulated advantage while held up */
    float adv_max;
    float adv_t0;    /* start of the current held-up stretch */
    float adv_cont;  /* the stretch continues until then */
    float chance;    /* passing opportunity open until then */
    float last_d;    /* longitudinal gap at the last step */
    float last_v;    /* its speed along the track at the last step */
    int mode;        /* as a draft target: 1, or 2 (1 in 100) to follow bumper to bumper */
} Opp;

/* Performance tables: braking, lateral and drive capacity by total vertical load (15 points up to the maximum load),
   corner speed by curvature (15 points up to 1 / min radius) and the brakes' deceleration by speed (32 points every
   3 m/s). Race mode: AIPerfUsage fractions applied. Each vehicle builds them once (its waypoint profile); each car
   then rebuilds its own every 5.5 + 2r s with its tyres' grip (warm-up, wear), as the game does. */
typedef struct PerfT {
    float a[15], lat[15], latb[15], d[15], v[15], dec[32]; /* lat: table C, latb: table B (sub_598D90) */
    float sl, sk;             /* scales: 14 / max load, 14 x min radius */
    float m, cl, kd, se;
    float rc, fr, rbar;       /* the acceleration estimate's rolling: tyres' RollingResistance / rate (sum), drag torques, driven radius */
    float kt;                 /* the tables' drag, the drag plus the tyres' rolling at 64 m/s (+0x37F4; kd is the drag alone) */
    int drive;                /* 0 rear, 1 all, 2 front wheel drive */
    int ok;
    unsigned ver;             /* port: a new number at each build (the corner speed cache, cv_cached) */
    float pw;                 /* maximum power over mass at the build, W/kg (the vehicle's +14332, phys_power_weight) */
    /* ~Slicks In The Wet (port.h): with a slick on a wet track the capacities' factor at each speed (perf_slick), from
       the wheels' grips and the wetness the tables were built with (phys_ai_slick_tables); sw_on 0 otherwise */
    int sw_on;
    float sw_w, sw_g[4][4];
    int sw_s[4];
} PerfT;

/* ~Slicks In The Wet: the factor of the tables' capacities at v, the grip a slick keeps in the wet at that speed over
   the WetLatLong the tables were built with (physics.h phys_slick_table_ratio, written once for the controller and the
   walks); 1 without a slick on a wet track. */
static inline float perf_slick(const PerfT *pt, float v) {
    return pt->sw_on ? phys_slick_table_ratio(pt->sw_w, pt->sw_g, pt->sw_s, v) : 1.0f;
}

/* Port cache of plan_speed: the corner speed corner_v gave for a waypoint, with what it was computed from (the
   curvature's bits, the tables and their build, the waypoint's geometry stamp). A hit is the value corner_v would give
   again, to the bit; anything changed is a miss. */
typedef struct CvEntry {
    int wp, side;
    unsigned kap, cl, ver, geo;
    const PerfT *pt;
    float v;
} CvEntry;
#define CV_CACHE 64

typedef struct Bot {
    int tmp_body; /* Delay Vehicle Graphics: the temporary vehicle's body it is drawn with meanwhile (0 its own) */
    float pos[3];
    float rot[9];
    float yaw;
    float speed;
    float vel[3];
    /* What the drawing carries its pose by between ticks (phys_shown_motion): its origin's velocity and its spin. */
    float show_v[3], show_w[3];
    /* Drafting (spec_annexes_physique 4): the body's mean acceleration over its last tick, and the mean of its two wake
       samples (world air speed), given to its physics at each tick. */
    float acc[3], wake[3];
    float mass; /* with its fuel: the other car's share of a contact's depth (spec_contact 9) */
    int ctest, crec; /* its collision passes that tested the track and its contact records (journal) */
    int jl_wp, jl_br, jl_crec; /* "lanelog" only: its waypoint, branch and contact records at the last tick */
    float jl_vmax;             /* "lanelog" only: its highest speed on the pit branch going in */
    float fuel;
    float lap_fuel;
    float last_burn;
    float best;
    float release;
    float stop_until;
    float stall[3];
    float stall_yaw;
    float home[3];
    float home_yaw;
    float nrm[3];
    float roll;
    float prev[3];
    int wp;
    int laps;
    int team;
    int branch;
    int stop_wp;
    /* The game's stall waypoint (0x56EC, set by sub_430000 at each session): the stall stub of the car's pit (the
       one-point branch GAME_SLOTS + pitlanes + pit, sub_41B2B0), else the waypoint nearest the stall (sub_41AEE0); -1
       for the safety car. stall_lk: the waypoint it links to (its wp_ptrs link, +0x19C: a stub's lane point beside the
       stall), which the braking walk gives the curvature 0.8; -1 for a waypoint without a link (no stub: Brianza_JR).
       stall_turn: such a waypoint without a link approached as a stub's, the car turning into its box (the port's choice
       ~AI Turns Into Its Stall, approach_stall; fixed for the session). */
    int stall_g, stall_lk, stall_turn;
    /* The stall's distance the approach keeps (0x597C, sub_429D50): its waypoint's lane distance less the car's
       waypoint's, within -10 to 50 m the horizontal distance from R to it (with a link) or 100 (without); 0 after a
       placement and at the stop (sub_4304B0, sub_42B5B0, the stop); the walk's factors read it (spec_garage 10.7). */
    float stall_d;
    int state;
    int outbound;
    /* Marked "in the pits" (the pit object's +2032, sub_47FA60 / sub_560290 / sub_560490 as landmarks): from its
       garage, or since it took the pit lane from the track; not when it left a grid slot (the rolling start's grid in
       the pit lane included). Only a marked car is checked for "Exiting Pits Under Red" at the exit. */
    int pit_mark;
    int to_box;
    int want_pit;
    /* It came into the lane by the pit entry: past the XPITIN line (sub_482890: event 4 to the controller, sub_4292C0, its
       state 9 and line speed Vp; sub_560290, its stop state 2 to 4), until the XPITOUT line (pit_out_line). Not a car that
       left its garage (spec_phares 3.4, spec_stands 8.4). On the pit branch before that line a car from the track is the
       game's state 8 (lane_state8). */
    int lane_entry;
    /* Past the pit exit's line (XPITOUT, the game's event 5 to the controller, sub_482890 -> sub_4292C0): its line speed
       back to 500 (the lane's limit Vp off) and out of the lane's register (sub_55DA60), while its waypoints still run on
       the pit branch until they meet the main line. Down as soon as the car is out of the lane state. */
    int lane_out;
    int prev_valid;
    int lap_open;
    int leaving;
    int need_fuel;
    int line; /* 8 dry, 7 inside, 9 outside, 6 inside-3.5, 10 outside+3.5 */
    int lat_set;
    float lat;
    float pace;      /* target: 1 - (1 - Speed) * AIRange, at most 1 */
    float pace_now;  /* running pace that scales the line speed; drifts around pace in a race */
    float min_skill; /* MinRacingSkill / 100 after the AI Limiter mix */
    float form_step; /* Composure * 0.0001: how far the running pace moves per check */
    float slump;     /* step of a slump in progress, 0 when none */
    float form_next; /* session clock of the next 5 s form check */
    int grid;        /* 1-based grid slot (pole = 1), 0 when not starting from the grid */
    int gnum;        /* its place on the session's grid (grid + 1), also when it stands in its garage (the files of the
                        race's loading, ai_files_load); 0 none */
    int place;       /* 0-based place on the race grid, known whether it starts there or in the garage */
    int finished;    /* 1 took the checkered flag, 2 parked in the garage after it */
    int dq;          /* disqualified (finish status 3; out of the pits under the red light in a race): done as a finished car */
    int after_end;   /* its crossings after a timed race's end (spec_seances 4.3) */
    int sess_done;   /* outside a race: finished (status 1) at a crossing at the lap limit or after the end (results only) */
    float finish_at; /* clock of the pit request after the flag */
    float finish_t;  /* race time at the flag */
    int s1;          /* race: 1 once past the sector 1 line since the green, 2 once past the finish line */
    float start_off; /* standing-start lane offset added to the line target */
    float start_run; /* metres driven since the green, for the 100 m lane hold */
    float line_lock; /* no line change before this clock */
    /* The throttle's blips on the grid in the lights' phase (sub_430FC0): the clock the current part began (+0x5948)
       and the clock it ends (+0x594C), both 0 at every placement (sub_4304B0), and whether it is a press (+0x5950,
       turned over at each part's start, kept through the placements). */
    float blip_t0, blip_end;
    int blip_up;
    float line_until;
    float steer;
    float brake;
    float spd_hist[3];
    float thr_hist[3];
    float brk_hist[3];
    int hist_i;
    /* A remote car of the multiplayer (ai_set_remote): shown from its messages, never simulated; hidden, out of the
       contacts, its present parts as its machine sent them. */
    int remote, rm_hidden, rm_collide;
    unsigned rm_parts;
    float rm_fade; /* a remote car's contact impulse factor (AiRemote.fade) */
    int rm_st_due, rm_why_due; /* a remote car's finish status from its machine, applied after its crossings (ai_remote_status) */
    float rm_t_due;
    /* a remote car's pit stop from its machine (ai_remote_stop): the animated crew's, its wheel centres measured once a
       call (rm_wheels_due: at its next tick, the car loaded) */
    AiCrewStop rm_stop;
    int rm_stop_on, rm_wheels_due;
    int hist_on;
    float composure; /* talent Composure, raw, 0 when the block has none */
    float crash;     /* talent Crash and CompletedLaps (%), read for the simulated end of a session only */
    float done_laps;
    float skill;     /* talent Speed kept, 0..1 (1 without a block: the vehicle's +0x589C), the simulated laps' draw */
    int slot;        /* vehicle slot of the session: 1 + the order the car was added (the player is 0); never moves */
    int booted;      /* taken out of the session by the monitor's Boot */
    float aggr;      /* talent Aggression after the PLR scale, constructor 1 */
    /* The game's +0x5880, 4 - a from the AI's making for the session (sub_430000), 4 once its state 8 ran on the track
       (sub_42C020 writes 4 there each tick; nothing else writes it): 1 since then, until the next session (bot_wipe).
       The side-by-side release and the follow margin read it (relax_of). */
    int relax4;
    int yield_slot;  /* cars ahead that already forced a slower target */
    float lat_off;
    float mistake_next;
    int mistake_armed;
    int rec;          /* recovery step, REC_* (0 = driving) */
    int recovering;   /* back on an edge line after a recovery, until the car is healthy again */
    int retired;      /* 1 leaving the road to retire, 2 parked in the garage */
    int engine_cut;   /* its engine is cut at the next physics call (a retiring car's 5 s checks in a race) */
    int dnf_why;      /* retirement reason as the monitor names it: 0 none, 1 engine, 6 accident, 9 fuel */
    int wheels_off;   /* wheels torn off, from the car's own physics state */
    int eng_dead;     /* engine destroyed */
    float rec_lat;    /* latitude aimed at during a recovery or a retirement */
    float slip_n;     /* spin counter: +5 per step with more than 0.5 rad of drift, -1 otherwise */
    float rec_guard;  /* clock guard after a recovery move */
    float stuck_next; /* clock of the next 4 s stuck sample */
    float stuck_pos[3];
    /* The last instant the car was above 0.8 of its line speed (or 40 m/s), +0x57E4: 0 at a placement (sub_4304B0),
       the session's double + 5 s at the AI's reset (sub_42D560), which holds its slow-car tests off for those 5 s. */
    float ok_t;
    float wob_amp, wob_per, wob_rho; /* slow sine wander on the line latitude */
    float check_next; /* clock of the next 5 s retirement check */
    float adv_next;   /* clock after which the advantage memory fades next (sub_4316E0's 0x56F4; -1 at a placement) */
    /* The partner under a pending caution (0x5ACC: the opponent record of the first car met ahead or alongside with my nose
       ahead while a caution with the order frozen is pending, sub_42D9D0; cleared by sub_42D260 once no caution is pending
       and by every placement, sub_4304B0): its index + 1 (PL_ID + 1 the player's car), 0 none. */
    int partner;
    int plan_ready;   /* the session plan is set */
    int plan_n;       /* planned stops */
    int plan_lap[6];  /* laps after which stop i is due */
    int plan_end[6];  /* stop i ends an outing (back to the garage) */
    int relay;        /* current relay index */
    int n0;           /* laps at the last stop */
    int done;         /* no more outings this session */
    float fuel_target;  /* litres the next refuel sets */
    float garage_until; /* not out of the garage before this clock */
    float garage_test;  /* next 4 s garage-exit test */
    int green_go;       /* outside a race: its first tick in the session's green (phase 5) has come since its AI was made
                           for the session; until then it waits in its garage (state 0, sub_430FC0) */
    float line_check;   /* clock of the pit decision after a line crossing (+2 s) */
    float thr_cap;      /* throttle ceiling of the slip reaction, back toward 1 each step */
    float u_prev;       /* front tyre use blend at the previous step, before its cap */
    float slip_until;   /* the clock up to which the slip reaction is frozen (+0x3E6C): a wheel under 50 N */
    float pend_imp[3];  /* contact impulse owed by another car, applied at this car's next step */
    float pend_pt[3];
    int pend_on;
    /* The game's general pass (spec_contact 16.1): where the car's state stands during the tick's passes (its passes run
       ahead, else its own buffer), what its call left for its collision pass, its fuel before the call. */
    void *cur;
    PhysAiAhead mv;
    float fuel0;
    float hit_j, hit_pt[3]; /* its strongest record since ai_sound (the hit's sound) */
    int hit_surf;
    float scr_vol, scr_pitch, scr_pt[3]; /* the body scraping its last collision pass left (sound 39, ai_sound) */
    Opp *opp;        /* one per AI index, then the player (PL_ID): g_cap + 1 (bots_room) */
    float cap_a;      /* traffic ceiling of the second pedal pass (500 = none) */
    float cap_b;      /* traffic ceiling of the target speed */
    float a_mode;     /* A as the mode leaves it before the traffic: the file law in formation and in the caution queue,
                         else 500 (sub_42C020; read by the anti-contact rule, sub_428A00) */
    /* The obstacle mark (sub_429D50): the live mark of another car that gave the braking walk its smallest margin
       (at or under 0), kept 2 s after its last sight or until the car reaches its waypoint: its waypoint + 1 (0 none)
       and its band (inactive while hi <= lo; "none" is 1, -1). The lateral bounds pass it (aim_bounds). */
    int ob_at;
    float ob_lo, ob_hi, ob_until;
    int free_lo, free_hi; /* at the end of the last tick, no car alongside on that side (sub_42D260) */
    float lo_b, hi_b; /* traffic latitude bounds of this step */
    float lo_prev, hi_prev; /* held bounds, line latitudes (0.1 m looser) */
    float o1_lo, o1_hi;     /* side-by-side: the offset never aims past the car alongside */
    float side_lo, side_hi; /* a car is alongside on that side until then */
    int sigma;        /* passing side: -1 low, +1 high, 0 none */
    float sigma_until;
    int sigma_tick;   /* side being used for a pass this step */
    int queue;        /* cars queued ahead of this one */
    int bound_n;      /* bounds tightened by a pass this step */
    float margin_h;   /* speed margin of the planner (smoothed target - speed) */
    float acc_trend;  /* 0.2 (|V + A 1 s| - |V|): the acceleration trend the others read (+0x57C8) */
    float thr_out;    /* throttle sent at the last step (test log) */
    int exit_phase;   /* leaving the stall: 10 steering out at full lock, 19 rejoining the lane line */
    int force_on;     /* a lateral target is imposed (stall exit, stall approach) */
    float force_lat;
    int stall_brake;  /* at the stall (or past it): full brake until stopped */
    int stall_aim0;   /* within half K of the stall: the aim on the current waypoint (slot 0) */
    /* ~Shared Stall Waits A Lap (port choice): its stall taken by another car of its pit, the car holds on the lane
       short of it this tick (hold_for_stall: ceiling A hold_v, the brake at the hold point); hold_by the car it waits for
       + 1 (an AI index, PL_ID the player's car; 0 none) and since when, for the journal only. */
    int stall_hold;
    float hold_v;
    int hold_by;
    float hold_t0;
    /* ~AI Careful In Pit Lane (port choice): in the lane, a car in its path ahead this tick (lane_care: ceiling A care_v,
       without the traffic's 5 m/s floor; the brake 1 under 0.5 m/s). */
    int care_on;
    float care_v;
    float front_z;    /* front of this car's body (model frame), for AIW poses */
    float half_thr_until;
    float half_brk_until;
    float shove_until;
    float margin_until;
    float wsteer[4], wroll[4], woff[4][3];
    /* The player's car under the AI: its model drawn that far (car space) behind its object's frame (phys_player_shift);
       0 for the others. */
    float pl_shift[3];
    /* The trigger lines its last collision pass cut, and those it met there (the pass before did not cut them:
       phys_trigger_bits); each met line's crossing, the tick's clock less the part of the tick before it (by TRIGGER_*
       bit, sub_595580). */
    int trig, trig_met;
    double cross_t[TRIGGER_N];
    /* The drawing's (spec_objets_etat 2, 3): each wheel's spin at its last tick, the image of its TREAD materials. */
    float wspin[4];
    int tread_img, tread_w[4];
    /* Its discs' temperatures (its axle's, deg C), for their glow (spec_objets_etat 7). */
    float disc_t[4];
    void *car;
    unsigned char up_code[8], up_has; /* a replayed car's own upgrade code (its entry's), up_has 0 for none */
    char name[48];
    char team_name[32];
    char cls[16];
    char veh_dir[PATH_CAP];
    char livery[64];
    int body; /* GEN slot, 0 = the player's mesh */
    /* Lateral law and steering (one tick = 1/40 s). Latitudes from the waypoint centre. */
    float off1, off2;       /* offset of the aimed latitude from the line, and the inner offset */
    /* The point the waypoint step and the steering measure the car by (sub_595520, spec_steer 3.8 bis): the reference
       point R of the placement, on the CG's axis at the body's front, at the front contact level (world). The CG
       (world) for the tick's bounds (sub_427F30). Both pulled with the car. */
    float ref[3], cgw[3];
    float pass_q[3];        /* where the car crossed the line of the waypoint it passed */
    float pass_len;         /* length of that waypoint's segment */
    int pass_w0;            /* current waypoint when that was recorded */
    int step_w;             /* the waypoint the step started from when it passed one (sub_425CC0's latitude) */
    int pro_o1;             /* the human-to-AI prologue's lateral offset is due once the aim is known */
    int new_wp;             /* the current waypoint changed this tick */
    int aim_ok, aim_wp, aim_slot;
    float aim_frac;
    float lam_line;         /* line latitude at the aimed waypoint */
    float lam_car;          /* car latitude at the current waypoint */
    float lam_line_e, lam_car_e; /* the same from their waypoint's line point (the game's +0x573C, +0x5744) */
    int on_track;           /* within 1 m beyond the AIW road edges */
    float edge_lo, edge_hi; /* road edges over the aim window, from each line point */
    float wfar_lo, wfar_hi; /* far edges over the aim window, from each line point (sub_425CC0): the far band of the
                               modes that keep only the reachable range (17, 21, 22, 25) */
    float r_lo, r_hi;       /* reachable range at the aimed waypoint */
    float t_vel;            /* latitude of the velocity line there */
    int range_dirty;
    float rmin, rmax, bmin, bmax; /* far and road bands of the window */
    /* What the braking walk of the next tick reads of the lateral law (sub_429D50, spec_speed 7), counted from the line
       point of the waypoint they were measured at, as the game keeps them: the aimed latitude (+0x56F8) and the road
       band's bounds (+0x5724, +0x5728, met at their middle when they crossed), and the bend summed by the last walk
       (+0x3ED8). */
    float lat_e, band_lo_e, band_hi_e;
    double bend_all;
    int fade_old;           /* line change in progress: old line, its offset, weight, rate, closest gap */
    float fade_off, fade_w, fade_rate, fade_emin;
    float tpos[3], trot[9]; /* pose at the start of the last tick, for the pose between ticks */
    /* Speed planner of the tick */
    float h_now;            /* smallest margin of the braking walk */
    float h_prev;           /* smoothed, damped margin of the last tick */
    int damp_mode;          /* sign damper: 0 settling, 1 braking, 2 comfortable */
    float f1;               /* factor of the first segment of the walk */
    float b_dec, a_m;       /* deceleration and acceleration available now */
    float place_t;          /* clock of the last placement: no grip reaction for 1 s */
    PhysInput cmd;          /* controls decided this tick, applied in the physics phase */
    /* Formation lap */
    int form;               /* 17 rolling, 24 before a standing start, 25 approaching the slot; 0 none */
    int ffile, frank, follow; /* file (0 A, 1 B), rank, car followed (index, PL_ID the player, -2 the leader) */
    int fline;              /* grid parity line */
    int flaps;              /* laps since the formation began */
    float fprog, fx;        /* lap distance and position along the formation */
    float fout, fboost;     /* smoothed file speed; +2 (boost - t) for 1 s after the start */
    /* slot_armed: the grid slot aimed at (the game's 0x57BC, set with the state 25 and kept until the approach ends or
       the car is placed: the walk brakes to 0 there, and the approach runs with sec1); stopped on the slot; keep the
       file to the line */
    int slot_armed, form_done, keep_file;
    int left_form;          /* left the rolling formation by the anti-contact rule (22, then 7): not put back in it */
    float arm_x, mis_t;     /* position when armed; clock of the last 6 s slot check */
    int sec1;               /* the first intermediate was crossed in a race's formation phase (the record's 0x3DD9) */
    int slot_wp;            /* waypoint of the grid slot, -1 none (slot_wp_of) */
    int slot_stub;          /* slot_wp is the AIW's own point of the slot (its one-point branch, grid + pitlanes): the car
                               and its walk take it from the main point it hangs from; 0: an AIW without the slot's
                               branch under ~AI Parks On Its Grid Slot, slot_wp the main loop's point the slot is taken
                               to hang from, slot_pos the slot */
    int slot_in;            /* stub 0: the car passed slot_wp with its slot aimed at, as a car of a slot with its branch
                               goes into the branch's point there (advance): its walk ends on the slot */
    float slot_pos[3];      /* stub 0: the slot's place (track_grid) */
    /* Full-course yellow */
    int ystat;              /* 0 racing, 10 in the caution queue, 9 green given, line not crossed yet */
    int yel;                /* 21 second file, 22 first file, 14 to the pits under the caution; 0 none */
    int yq;                 /* in a file of the queue */
    int yahead;             /* ahead of the player when the green was given (passing before the line) */
    int yst_prev;           /* state at the last tick (pit exit under the caution) */
    float yfail;            /* time the second-file line was refused */
    int lucky;              /* lucky dog: let past the safety car, back in the queue at its next line */
    /* Seen from the monitor */
    float rpm;              /* engine rpm of the last step */
    int gear;               /* gear of the last step */
    float last_lap;         /* last lap time */
    float cur_split[2], best_split[2]; /* HUD only: sector 1 and 2 times of this lap and of the best lap */
    float prev_best;        /* HUD only: the best lap before the last one beat it, 0 none */
    float water_c, oil_c, oil_kpa, fuel_kpa; /* gauges, filled for the watched car only */
    float l0;               /* limit of the walk's first point */
    float rec_target;       /* expected speed (planner target held under B), read by the slow/sound tests */
    float flip_t;           /* CrashRecovery: time upside down */
    float safe_pos[3], safe_ang[3]; /* CrashRecovery: last sound pose (origin, the game's angles) */
    int safe_ok, fail_n;    /* CrashRecovery: pose recorded, checks with two or more wheels without a ground triangle */
    float rm_t, rm_ref[3];  /* Vehicle Removal: time stationary, the point it is measured from */
    int cmd_on;
    int veh;                /* its vehicle (g_veh, the physics definition) */
    char veh_file[192];     /* its .veh */
    float snd_shaft, snd_torque, snd_frac; /* what its sounds read of its last tick (ai_sound); no part of the simulation */
    /* Tyres and damage as the strategy reads them, taken from its physics at each step (spec_ia_pneus,
       spec_degats_ia): wear grip, AIPitThreshold, tread and warm-up of each wheel, the mechanical state (0 sound, 1
       has to pit, 2 out) and the drag excess; the service chosen at the stall (wheels, repair level), done when the
       car leaves it. */
    float wg[4], wpit[4], tread[4], warm[4];
    int compound;        /* the compound mounted at the session's preparation (spec_meteo 6.1), or by the port's
                            ~AI Weather Tyre Stops at a stop; the player's car under the AI: its own when the AI took it */
    int wx_asked;        /* ~AI Weather Tyre Stops: its weather asked for the stop it is making (journal only) */
    int wx_back;         /* ~AI Weather Tyre Stops: the dry compound it had before its rain tyres (-1 none) */
    float wline;         /* ~Dry Line: the wetness its wheels met over its last lap's length (-1 none yet: w_on) */
    float dry_log_t;     /* test word "drylog": its last line's time, and the laps it said */
    int dry_laps;
    int mech;
    float dmg_x;
    PhysMechWhy mwhy;    /* what last changed the mechanical state (journal only, "mechlog") */
    int mech_seen;       /* "mechlog": the state of the last line */
    int svc_mask, svc_repair, need_service;
    /* The service's pit jacks (sub_563220 as a landmark): the clock it began at, the tyres' part of it (their time and
       its random delay, 0 without tyres), and whether the car stands on them (its physics then runs at its stall). */
    float svc_t0, svc_tyres;
    int svc_jacks;
    /* The player's car under the AI holding at its stall for the player's service it took over (pl_reset, sub_42D560:
       the game's state 2 there; ai_player_serving): the service's own tyre lines for its jacks' law (svc_lines; the
       vehicle's offered lines tire_menu otherwise), its own times, its release race.c's pit object ends. */
    int svc_kept, svc_lines;
    /* The port's animated pit crews (crew.h, ai_crew_stop, AiStopTimes; nothing of the game reads these): its crew called
       (crew_on: in the lane for its stall, until it is back on the track or in its garage), at crew_call, the car's
       approach (its point R within 30 m of its stall's mark) at crew_app (< 0 not yet), its wheel centres from R then
       (car axes), the tyres of its last service; ~Pit Crew Sets The Minimum Stop's holds of that service's jacks (each
       wheel up until, 0 none) with the law's own drop of each wheel and whether the law lifts it. */
    int crew_on, crew_mask;
    float crew_call, crew_app, crew_wheel[4][3];
    float svc_hold[4], svc_down0[4];
    int svc_lifted[4];
    /* The fuel's flow of the service (sub_560670, sub_563220): on when the target is above the tank at the service's
       start; the tank then, the clock the flow starts at (the start + FuelTime[2] + the draw x FuelTime[1]); the
       fuel's, tyres' and repair's times of the service (B_e, B_p, B_d, 0 when not done), for the player's car's
       description. svc_flow_dt: the flow's delay from the start, set by service_time. */
    int svc_flow;
    float svc_from, svc_flow_t0, svc_flow_dt, svc_be, svc_bp, svc_bd;
    int driver_out;         /* finished and stood 15 s in a race: the driver has left the car (sub_5A0DA0 as a landmark) */
    int window;             /* PitWindow + a draw of -1..1 (laps between stops), 0 none (spec_stands 3.2) */
    int tsec;               /* timing sector: 0 past the line, 1 past sector 1, 2 past sector 2 (spec_safetycar 3.5) */
    int mark;               /* lap open (spec_classement 3): 0 not yet in a race, 1 past sector 1, 2 past the line */
    int stsec;              /* the timing sector and the scoring distance the order reads (spec_classement 1.3), */
    float sdist;            /* held from the retirement on */
    /* Several driving lines (spec_peloton 4.5, 4.10, 4.12): the preferred line and the clock of its next draw; the draft
       target (an AI index, PL_ID the player, -1 none), refreshed until draft_until, not changed before draft_lock, and
       the countdown before taking its line; the player's last four latitudes; the free lateral gaps, ahead and behind
       on each side (0 low, 1 high), of this tick and the last. */
    int pref, draft;
    float pref_next, draft_until, draft_lock, draft_timer;
    float pl_lat[4];
    int pl_lat_i;
    float gap_av[2], gap_ar[2], gap_av_prev[2], gap_ar_prev[2];
    /* The neighbours (sub_422720, sub_430A90; manual, "AI: the neighbour slots, the overtaking candidate and the
       opportunity's cancellation"): the car's links in the running order (ro_next toward the cars behind on the lap,
       ro_prev toward those ahead), its place on the lap there (0x5974) and, for a car without a current waypoint, the
       waypoint the order measures it at; then what each of its five slots last measured of the car it held, along its
       heading and across it (0x3F3C and 0x3F34 + 120 k): kept while the slot holds no car, a car 109.5 m away or more, a
       car at its garage or its stall, or a car whose waypoint is not found. */
    int ro_next, ro_prev, ro_wp;
    float ro_s;
    float sl_d[5], sl_y[5];
    /* The share of the half road free on each side of the car (sub_422D90 at each step: +0x5840 high, +0x5844 low), at
       most 0.05 less than at the last step; 1 on both while a line change fades in. rho_tick: the AI tick it was last
       taken in (rho_step). */
    float rho_hi, rho_lo;
    unsigned rho_tick;
    /* The braking walk's last step of the limit (+0x3EE0: the next point's corner speed x the pace less the limit
       before it) and its braking point (+0x56DC: the walk found a point whose limit is under the car's speed, held
       0.5 s). The pack's restraint on the stored advantage reads both (sub_42D9D0). */
    double walk_dl;
    int brk_on;
    float brk_until;
    PerfT perf;             /* its own tables, rebuilt every 5.5 + 2r s with its tyres' grip */
    float perf_ref;
    CvEntry cv[CV_CACHE];   /* port: plan_speed's corner speeds (cv_cached) */
    /* Autocalibrate AI Mode (spec_petits_systemes 2): the tables of its <scene>.ini (lateral and speed offsets by
       waypoint index, lt_n points, 0 none; sub_424F90), the learning's tolerance (+0x3E88) and lap error (+0x3E84), the
       learning step's state (+0x5748 the last latitude, +0x574C the bend's side, +0x5750 armed, +0x5754 the run of
       points off the line, +0x5758 the due clock), the bend summed to the aimed point by the last braking walk (+0x3EE8),
       its first tick of a test day seen, its garage exit asked by the start, and the chat's reply counter (+0x5A40). */
    float *lt_lat, *lt_spd;
    int lt_n;
    float lr_tol, lr_err, lr_prev, lr_due;
    double lr_bend;
    int lr_side, lr_armed, lr_run, lr_seen, lr_go, chat_k;
} Bot;

/* The field (g_cap bots), an unused bot at PL_ID (the player is no bot), then the safety car at SC_I: g_cap + 2 bots,
   made with their opponent tables by bots_room for the session's capacity. Before the first session, the two bots of
   an empty field. */
static Opp g_opp0[2 * 1];
static Bot g_bot0[2] = {{.opp = &g_opp0[0]}, {.opp = &g_opp0[1]}};
static Bot *g_bot = g_bot0;
static Opp *g_opp = g_opp0;
static void bots_room(int cap);
static int g_count;
/* A session without the local player's car (the kiosk; ai_set_no_player) and Autocalibrate AI Mode's tables (below). */
static int g_no_player;
static void lrn_room(void);
static void lrn_read(Bot *b);
/* The running order's ring (order_step): its head, -1 to make it again, and its count of cars. */
static int g_ro_head = -1, g_ro_n;

/* A bot made empty: what it remembers of the others emptied too, its table kept; the running order made again (its
   links were in the bot). */
static void bot_wipe(Bot *b) {
    Opp *o = b->opp;
    free(b->lt_lat);
    free(b->lt_spd);
    memset(b, 0, sizeof(*b));
    memset(o, 0, sizeof(Opp) * (size_t)(g_cap + 1));
    b->opp = o;
    b->wline = -1.0f;
    g_ro_head = -1;
}
static float g_run;
/* The session clock as the AI reads it (spec_multicorps 28): g_clock_s, the game's double (dbl_9D5C80) at the tick,
   which the readers of the world pass that take the double read at 53 bits, on both machines as race.c's clock (the
   marks' poster sub_4325A0, the first mistake's schedule sub_4304B0, the lights' phase sub_430FC0, the scoring's
   crossing sub_46C6F0, the stall's jacks and fuel sub_563220, sub_560670); g_clock, the controller's own float copy of
   it (+0x5838, the float of the double, set at each tick by sub_425CC0), which the rest of the controller reads. Until
   27 November 2026 the AI had only the float, the float of race.c's double: the double's readers took its rounding. */
static double g_clock_s;
static float g_clock;
/* The steward's functions of the formation and of the caution (sub_486690, sub_48B200, sub_4863B0, sub_48A3B0, sub_488180,
   the lights sub_4844A0: spec_multicorps 30) run in the game's frame, at Direct3D's 24 bits, on the clock's double: a
   comparison of the double exact, an operation on it rounded to a float at once (race.c's CLK24); the port runs them in
   the AI's tick (form_track, form_follow, roll_ready, yel_join, line_event's queue, yel_change, yellow_tick,
   ai_form_begin, ai_form_skip), given the tick's double. */
#define CLK24(x) ((float)(x))
static float g_pit_ms;
/* HDV AIAimSpeedsPerWP. The constructor's values, replaced when the file has the key. */
static float *g_lim_in, *g_lim_out;
static int g_pit_open, g_bytes;
static void *g_hold, *g_scratch;
/* PLR fractions of the theoretical tyre, used when the HDV AIPerfUsage entry is negative. */
static int g_crash = 3;      /* CrashRecovery bits */
static float g_removal = 30.0f; /* Vehicle Removal, s (PLR) */

/* The relocations' journal (port tool, PORTING "Car replacements (the game's rule)"): one line "reloc:" per car
   moved at once during a session (who, why, from, to), kept by the steps' thread and written to log.txt with the steps'
   test lines (race_simlog_take). Never from a worker (stage E): the moves are the controllers' and the race's. */
static char g_reloc_buf[4096];
static size_t g_reloc_len;
static unsigned g_reloc_count;

void ai_reloc_note(int who, const char *why, const float from[3], const float to[3], const char *detail) {
    char line[320], name[16];
    float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    size_t n;
    if (who == -1) snprintf(name, sizeof(name), "player");
    else if (who == -2) snprintf(name, sizeof(name), "sc");
    else snprintf(name, sizeof(name), "ai%d", who);
    g_reloc_count++;
    n = (size_t)snprintf(line, sizeof(line), "reloc: %u t=%.2f %s why=%s from (%.2f %.2f %.2f) to (%.2f %.2f %.2f) moved %.2f m%s%s",
                         g_reloc_count, g_clock, name, why, from[0], from[1], from[2], to[0], to[1], to[2],
                         sqrtf(dx * dx + dy * dy + dz * dz), detail && *detail ? " " : "", detail ? detail : "");
    if (n >= sizeof(line)) n = sizeof(line) - 1;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

/* The journal's name of a car: -2 the safety car, else its index. */
static int bot_who(const Bot *b) {
    return b == &g_bot[SC_I] ? -2 : (int)(b - g_bot);
}

/* Test word "lanelog" (port tool; PORTING "AI: lane entry, from the pit request to the XPITIN line"): one
   line "lane:" in the relocations' journal when an AI car coming from the track takes the pit branch (enter), passes
   the wp_wpse point (wpse), crosses the XPITIN line (xpitin, with its highest speed on the branch since it took it),
   marks its waypoint braking on the branch (mark, lane_brake_mark), meets a timing point in order (timing, point 1 or
   2 the sectors, 0 the line; every car, the player's under the AI too), and at each new contact record of a car in the
   lane (contact: the nearest other car, its gap along my heading, positive ahead, its
   side offset, and the closing speed, positive when I come onto it). Steps' thread only; it reads, never writes, the
   simulation. */
static int g_lane_log;

void ai_test_lanelog(int on) {
    g_lane_log = on;
}

/* Test word "mechlog" (port tool; PORTING "AI: the launch holds the engine's speed (the game's rule)"): one line
   "mech:" in the relocations' journal at each change of a car's mechanical state (spec_degats_ia 1): the rule that set
   it (drag over 0.15, a wing lost, a wheel torn off, a failure, Vehicle Removal, the repair), for an impact the
   record's impulse, surface and point in the car's axes, and the car's state, speed and place (mech_notes). Steps'
   thread only; it reads, never writes, the simulation. */
static int g_mech_log;

void ai_test_mechlog(int on) {
    g_mech_log = on;
}

static void lane_note(const Bot *b, const char *what, const char *detail) {
    char line[320];
    size_t n;
    int who = bot_who(b);
    n = (size_t)snprintf(line, sizeof(line), "lane: t=%.2f %s%d %s st=%d le=%d ob=%d lo=%d v=%.1f x=%.1f z=%.1f wp=%d %s", g_clock,
                         who == -2 ? "sc" : "ai", who == -2 ? 0 : who, what, b->state, b->lane_entry, b->outbound, b->lane_out,
                         b->speed, b->pos[0], b->pos[2], b->wp, detail ? detail : "");
    if (n >= sizeof(line)) n = sizeof(line) - 1;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

/* One line "slot:" in the relocations' journal when the approach sets a car on its grid slot (slot_approach): where its
   point stands from the slot (short of it along the slot's heading, aside, the heading's gap in degrees) and the slot's
   kind (the AIW's branch, or the port's approach of a slot without one). Steps' thread only. */
static void slot_note(const Bot *b, float along, float aside, float dot) {
    char line[200], name[16];
    size_t n;
    if (b == &g_bot[PL_ID]) snprintf(name, sizeof(name), "player");
    else snprintf(name, sizeof(name), "ai%d", bot_who(b));
    n = (size_t)snprintf(line, sizeof(line), "slot: t=%.2f %s on its grid slot %d: %.2f m short, %.2f m aside, heading off %.1f deg (%s)",
                         g_clock, name, b->grid, along, aside, sim_acosf(dot < -1.0f ? -1.0f : dot > 1.0f ? 1.0f : dot) * 57.29578f,
                         b->slot_stub ? "the AIW's branch" : "no branch: the port's approach");
    if (n >= sizeof(line)) n = sizeof(line) - 1;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

void ai_reloc_take(void (*emit)(const char *line)) {
    char *p = g_reloc_buf, *e;
    if (!g_reloc_len) return;
    while (*p && (e = strchr(p, '\n')) != 0) {
        *e = 0;
        emit(p);
        p = e + 1;
    }
    g_reloc_len = 0;
    g_reloc_buf[0] = 0;
}

static int g_watched = -1;   /* car shown on the monitor */
/* Its wheels for the tyre sounds (ai_tyre_sound), taken at its 40 Hz tick; on = taken since the car was chosen. */
static struct {
    int on;
    float g[4], fmax[4], vc[4];
    int roll[4], skid[4];
    /* the force feedback's (ai_ffb_wheels, Mimic Steering): each wheel's rotation, the front ones' contact, the ground
       class under each */
    float omega[4];
    int contact[2], surface[4];
} g_watch_tyre;
static unsigned g_tick_n;    /* AI ticks run */
static float g_mistakes;
/* Race form: field order pushed by race.c, PLR AI Limiter, slumps running across the field. */
static int g_order_race, g_field;
static int g_place[GAME_OPPONENTS_MAX];
static float g_limiter;
static int g_slumps;
/* Race control from race.c, the first AI finisher, and the one-time standing-start lane split. */
static AiRace g_race = {0, -1.0f, 0, -1.0f, 0, -1, 0};
static int g_ai_flag, g_start_done;
/* Full-course yellow pushed by race.c (see the caution block). */
static AiYellow g_yel;
/* Pit strategy: planned litres per lap, laps per litre as the player estimate counts them, the
   session fuel multiplier, the pit timings, and the 18 s spacing of garage exits. */
static float g_mf;
static float g_last_out = -1000.0f;
/* GDB GarageDepth: the straight run out of the garage, wheel centred (0 when absent). */
static float g_garage_depth;
/* HDV AISlipReaction (front grip-loss prediction, throttle recovery rate), each at least 1;
   PLR AI Power Calibration bits (1 power, 2 gearing, 4 fuel); AI burn multiplier. */
static int g_calib = 7;
/* Traffic: lines of the AIW, free distance ahead per waypoint, side and lateral step (k = 0..7 m),
   car length and width, the player's speed trend. */
static int g_lines = 1;
static int g_pit_path = 7; /* the AIW's pitlanepaths (first value): the line asked for in the pit lane */
static float *g_free;
static int g_free_n;
static float g_player_acc, g_player_prev_v;
static PhysRival g_player_rival;
/* The human player's car's place, world: the position of its vehicle's 40 Hz object (+0x2898), which the full model's
   step writes at every step (sub_593310): the body's CG + R o, the whole car's CG aimed at by the placement
   (phys_draft_point; spec_controle_ia 16). Every reader of another car's place takes it (the pack, the lane, the
   slow car's marks, the formation's and the safety car's distances), the AI cars being read at theirs (their CG). Until
   21 November 2026 the port gave them the origin of the player's model. Set at each tick (ai_tick). */
static float g_pl_x[3];
/* The AI runs on fixed ticks of 1/40 s; the time left over since the last tick (poses between ticks). */
#define AI_TICK 0.025f
static float g_tick_acc;
/* The marks' writes (post_mark, post_full, the player's, a reset): a braking walk run ahead read them as they stood
   (walk_ahead_begin). */
static unsigned g_mk_gen;
/* Contact impulse an AI car gave the player, applied once the player's state is back. */
static float g_player_imp[3], g_player_pt[3];
static int g_player_pend;
static int g_player_on;
/* The human player drives (race.c gives his place, the pit lane and his garage included; g_player_on: on the track, out
   of the pits). The game's waypoint step and pack see every car that is out of its garage (sub_441F80: the vehicle's
   +0x5F08, sub_4625A0 steps sub_425CC0 for each of them, the human's included): the pack takes him wherever he drives
   but at his garage's spot or his stall (gather_near), the lane's register while his waypoint is on the pit branch
   (lane_busy_behind). His point R (the one sub_4245B0 and sub_424630 compare with his garage's spot and his stall). */
static int g_pl_drive;
static float g_pl_ref[3];
/* Toggle AI Control (spec_controle_ia): the player's car driven by the AI controller, as the bot PL_ID (the game's
   vehicle slot 0, after the safety car and before the field), its car the player's AI copy (phys_player_to_ai). While
   it drives, the others see the player's car as an AI car (spec 4.6): in their traffic, their drafting, at the AI to AI
   collision rate, without the slow human car's marks. The player's pit menu sets its service (race.c pushes it), its
   laps are the player's (race.c), and its stops and retirement are read back by race.c. */
static int g_pl_ai, g_pl_prologue, g_pl_stops;
/* The AI put the player's car in its garage at the end of a stop with the car's scoring status not 0 (sub_4292C0
   event 6 -> sub_480D90): race.c gives the car back to the player there (ai_player_home). */
static int g_pl_home;
/* The session's phase the player's car last saw while the AI held it waiting (state 0; sub_430FC0's +0x5814): its
   change to the green resets the car's AI outside a race. -1: none seen since the bot was made. */
static int g_pl_phase = -1;
static void pl_reset(Bot *b, int pit_state, int approach, const AiPlayerService *svc, double clock);
static float g_pl_fuel_to = -1.0f;
static int g_pl_mask, g_pl_repair;
static void pl_sync(Bot *b, float clock);
static void pl_prologue_offset(Bot *b);
/* Next once-a-second update of the AI cars (tyres, tables). */
static float g_sec_next;
/* The next of the AI discs' 8 Hz updates (spec_objets_etat 7). */
static float g_disc_next;
/* The track's GDB (ai_set_track_files): its event block, and the AIW beside it. */
static char g_gdb_path[PATH_CAP];
/* Season plan of the event (GDB): PitWindow, and the PitStopStrategies lines by driver (every line of the file: a
   driver of any car of the field, g_strat_room grown as they come). */
typedef struct Strat {
    char name[48], val[64];
} Strat;
static int g_pit_window;
static Strat *g_strat;
static int g_strat_n, g_strat_room;
static int wp_line(int index, TrackPoint *out);

static void yaw_rot(float yaw, float rot[9]) {
    memset(rot, 0, sizeof(float) * 9);
    rot[0] = sim_cosf(yaw);
    rot[2] = -sim_sinf(yaw);
    rot[4] = 1.0f;
    rot[6] = sim_sinf(yaw);
    rot[8] = sim_cosf(yaw);
}

/* Local -Z is the nose. yaw 0 looks down world -Z, the same axes as phys_place. */
static void heading_fwd(float yaw, float *fx, float *fz) {
    *fx = -sim_sinf(yaw);
    *fz = -sim_cosf(yaw);
}

/* Car axes from yaw and the road normal. Flat ground matches yaw_rot. */
static void axes_of(float yaw, const float nrm[3], float rot[9]) {
    float up[3], f[3], s[3], z[3];
    float ul, fl, sl, dot, hx, hz;
    up[0] = nrm[0];
    up[1] = nrm[1];
    up[2] = nrm[2];
    ul = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (ul < 0.2f) {
        yaw_rot(yaw, rot);
        return;
    }
    up[0] /= ul;
    up[1] /= ul;
    up[2] /= ul;
    hx = -sim_sinf(yaw);
    hz = -sim_cosf(yaw);
    dot = hx * up[0] + hz * up[2];
    f[0] = hx - up[0] * dot;
    f[1] = -up[1] * dot;
    f[2] = hz - up[2] * dot;
    fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl < 0.2f) {
        yaw_rot(yaw, rot);
        return;
    }
    f[0] /= fl;
    f[1] /= fl;
    f[2] /= fl;
    s[0] = f[1] * up[2] - f[2] * up[1];
    s[1] = f[2] * up[0] - f[0] * up[2];
    s[2] = f[0] * up[1] - f[1] * up[0];
    sl = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (sl < 0.2f) {
        yaw_rot(yaw, rot);
        return;
    }
    s[0] /= sl;
    s[1] /= sl;
    s[2] /= sl;
    z[0] = s[1] * up[2] - s[2] * up[1];
    z[1] = s[2] * up[0] - s[0] * up[2];
    z[2] = s[0] * up[1] - s[1] * up[0];
    rot[0] = s[0];
    rot[1] = s[1];
    rot[2] = s[2];
    rot[3] = up[0];
    rot[4] = up[1];
    rot[5] = up[2];
    rot[6] = z[0];
    rot[7] = z[1];
    rot[8] = z[2];
}

static void sit(Bot *b) {
    axes_of(b->yaw, b->nrm, b->rot);
}

static float wrap_pi(float a) {
    const float pi = 3.14159265f;
    while (a > pi) a -= 2.0f * pi;
    while (a < -pi) a += 2.0f * pi;
    return a;
}

static void snap(Bot *b, float hint) {
    float y = hint;
    float n[3];
    /* Same probe as the player's phys_place (+2 m). A hit far above the AIW point is a roof, not the floor. */
    n[0] = 0;
    n[1] = 1;
    n[2] = 0;
    if (!track_height(b->pos[0], b->pos[2], hint + 2.0f, &y, n) || y > hint + 1.5f || y < hint - 2.0f) {
        y = hint;
        n[0] = 0;
        n[1] = 1;
        n[2] = 0;
    }
    b->pos[1] = y + spin_ground_lift();
    b->nrm[0] = n[0];
    b->nrm[1] = n[1];
    b->nrm[2] = n[2];
    sit(b);
}

static int wp_xz(int index, float *x, float *z, int *branch);

static int nearest_branch(float x, float z, int branch) {
    int i, best = -1, n = track_line_count();
    float bd = 1e12f;
    for (i = 0; i < n; i++) {
        float d, px, pz;
        int pb;
        if (!wp_xz(i, &px, &pz, &pb)) continue;
        if (branch >= 0 && pb != branch) continue;
        d = (px - x) * (px - x) + (pz - z) * (pz - z);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static int branch_near(float x, float z) {
    int i, n = track_line_count(), best = 1;
    float bd = 1e12f;
    for (i = 0; i < n; i++) {
        float d, px, pz;
        int pb;
        if (!wp_xz(i, &px, &pz, &pb) || pb == 0) continue;
        d = (px - x) * (px - x) + (pz - z) * (pz - z);
        if (d < bd) {
            bd = d;
            best = pb;
        }
    }
    return best;
}

static int nearest_any(float x, float z) {
    int i, n = track_line_count(), best = -1;
    float bd = 1e12f;
    for (i = 0; i < n; i++) {
        TrackPoint p;
        float d;
        if (!wp_line(i, &p)) continue;
        d = (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* Dot of the step from->to with a unit heading. 0 when the step does not exist. */
static int step_dot(int from, int to, float fx, float fz, float *dot) {
    TrackPoint a, b;
    float dx, dz, len;
    if (to < 0 || !wp_line(from, &a) || !wp_line(to, &b)) return 0;
    dx = b.x - a.x;
    dz = b.z - a.z;
    len = sqrtf(dx * dx + dz * dz);
    if (!(len > 0.05f)) return 0;
    *dot = (dx * fx + dz * fz) / len;
    return 1;
}

/* The stall waypoint is a stub. Its wp_ptrs link is the pit lane. Return the
   waypoint whose next step follows PitOri, so the steer aims down the lane. */
static int lane_join(const Bot *b, int *branch_out) {
    TrackPoint spot, link;
    float fx, fz, dot, best;
    int spot_i, from, aim;
    spot_i = nearest_any(b->stall[0], b->stall[2]);
    if (spot_i < 0 || !wp_line(spot_i, &spot)) return -1;
    from = spot_i;
    if (spot.link >= 0 && wp_line(spot.link, &link) && link.branch != spot.branch) from = spot.link;
    if (!wp_line(from, &link)) return -1;
    heading_fwd(b->stall_yaw, &fx, &fz);
    if (branch_out) *branch_out = link.branch ? link.branch : b->branch;
    aim = -1;
    best = 0;
    if (step_dot(from, link.next, fx, fz, &dot) && dot > best) {
        best = dot;
        aim = from;
    }
    if (link.prev >= 0 && step_dot(link.prev, from, fx, fz, &dot) && dot > best) aim = link.prev;
    if (aim < 0 && from != spot_i) aim = from;
    return aim;
}

static int ahead_of(const Bot *b, int branch) {
    TrackPoint p;
    float dx, dz, fx, fz;
    int i = nearest_branch(b->pos[0], b->pos[2], branch);
    if (i < 0 || !wp_line(i, &p)) return i;
    heading_fwd(b->yaw, &fx, &fz);
    dx = p.x - b->pos[0];
    dz = p.z - b->pos[2];
    if (dx * fx + dz * fz < 0 && p.next >= 0) return p.next;
    return i;
}

/* wp_pos, before the dry latitude is applied. */
static void wp_center(const TrackPoint *p, float out[3]) {
    out[0] = p->x - p->px * p->dry;
    out[1] = p->y - p->py * p->dry;
    out[2] = p->z - p->pz * p->dry;
}

static int at_lat(int index, float lat, float out[3]) {
    TrackPoint p;
    float d;
    if (!wp_line(index, &p)) return 0;
    d = lat - p.dry;
    out[0] = p.x + p.px * d;
    out[1] = p.y + p.py * d;
    out[2] = p.z + p.pz * d;
    return 1;
}

/* The AIW keys the AI reads itself (aiw_lines): wp_score (lap distance and AIW sector), wp_dwidth and the header keys.
   The inside and outside lines are track.c's (spec_safetycar 3.1, sub_432510 / sub_422EA0 as landmarks: from the line
   point E, locked values kept where the file put them, the others from the widths). Until 12 November (night) the AI
   computed them here and put them over track.c's, which read the locked values from wp_pos (4 m off at Brianza_JR);
   since track.c reads them as the game does the two were equal to 0.1 mm at Brianza_JR and Jacksonville500. */
static float *g_aw_score, *g_aw_dl, *g_aw_dr;
static unsigned char *g_aw_sec;
static int g_aw_n, g_aw_ok;
static float g_aw_L;                    /* the AIW's lap_length */
static float g_tline_s[3] = {-1.0f, -1.0f, -1.0f}; /* AIW lap distance of the line, of sector 1 and of sector 2 */
static int g_ucy;                       /* ultracarefulyellow: the safety car's line 12 is the dry line */
static float g_sc_rel[2] = {0.85f, 0.95f}; /* SafetyCarReleaseDist */
static float g_draft_stick = 4.0f;      /* AIDraftStickiness */

static int track_lines_n(void) {
    TrackAi ta;
    track_ai(&ta);
    return ta.lines;
}

/* The wet line (spec_meteo 6.2): the line point of each waypoint at lambda = dry + (1 - k) (wet - dry), k = 1 - w (w
   the mean wetness, held to [0, 1]), wp_path[1] being the wet latitude; worked out for the whole lap at the session's
   start, then again 20 waypoints a frame in passes (latitudes, geometry, free road, then the speed profile of one
   vehicle a frame) whenever k has moved by more than 0.05 from the k they were made with. Every AIW installed has
   wp_path[1] = 0: in the rain the line slides toward wp_pos. */
static float *g_wlam;
static int g_wlam_n, g_wlam_on, g_wpass, g_wpass_i;
static float g_wk = 1.0f;
/* ~Dry Line (water.h): each waypoint's k from the surface where its two lines run (g_wki, the line built with it;
   g_wkn the last reading), read again once a second of the session (g_wk_t) */
static float *g_wki, *g_wkn;
static float g_wk_t = -1.0e30f;
static void free_point(int i);

static int wp_line(int index, TrackPoint *out) {
    if (g_wlam_on && index >= 0 && index < g_wlam_n) return track_line_at(index, g_wlam[index], out);
    return track_line(index, out);
}

/* x, z and branch of wp_line(i) (the wet line's point when it moved), without the rest of the point: the scans over
   every waypoint (nearest_branch, branch_near) read only these. */
static int wp_xz(int index, float *x, float *z, int *branch) {
    if (g_wlam_on && index >= 0 && index < g_wlam_n) return track_line_xz(index, 1, g_wlam[index], x, z, branch);
    return track_line_xz(index, 0, 0, x, z, branch);
}

static float wet_k(void) {
    float w = 0.5f * (weather_wet_on() + weather_wet_off());
    return 1.0f - (w < 0 ? 0 : w > 1.0f ? 1.0f : w);
}

/* ~Dry Line: the game's k = 1 - (w_on + w_off) / 2 at waypoint i, its w_on the surface's wetness where its dry line
   runs and its w_off where its wet line runs (the game's wetnesses of the path and off it, read where the two lines
   are); the game's k where the map has neither. */
static float wet_k_at(int i) {
    TrackPoint p;
    float x, z, a, b;
    int br;
    if (!water_surface_present() || !track_line(i, &p)) return g_wk;
    if (!track_line_xz(i, 1, p.dry, &x, &z, &br)) return g_wk;
    a = water_surface_wet(x, z);
    if (!track_line_xz(i, 1, p.wet, &x, &z, &br)) return g_wk;
    b = water_surface_wet(x, z);
    if (a < 0.0f || b < 0.0f) return wet_k();
    a = 0.5f * (a + b);
    return 1.0f - (a > 1.0f ? 1.0f : a);
}

static void wet_lat_point(int i) {
    TrackPoint p;
    float k = g_wki && i < g_wlam_n ? g_wki[i] : g_wk;
    if (track_line(i, &p)) g_wlam[i] = p.dry + (1.0f - k) * (p.wet - p.dry);
}

/* The session's start: the whole lap with the current k. */
static void wet_line_start(void) {
    int n = track_line_count(), i;
    free(g_wlam);
    free(g_wki);
    free(g_wkn);
    g_wlam = g_wki = g_wkn = 0;
    g_wlam_n = g_wlam_on = g_wpass = g_wpass_i = 0;
    g_wk_t = -1.0e30f;
    g_wk = wet_k();
    if (n <= 0) return;
    g_wlam = xmalloc(sizeof(float) * (size_t)n);
    g_wlam_n = n;
    if (water_surface_present()) {
        g_wki = xmalloc(sizeof(float) * (size_t)n);
        g_wkn = xmalloc(sizeof(float) * (size_t)n);
        for (i = 0; i < n; i++) g_wki[i] = g_wkn[i] = wet_k_at(i);
    }
    g_wlam_on = 0;
    for (i = 0; i < n; i++) {
        wet_lat_point(i);
        if ((g_wki ? g_wki[i] : g_wk) < 1.0f) g_wlam_on = 1;
    }
}

static void aiw_free(void) {
    free(g_aw_score);
    free(g_aw_sec);
    free(g_aw_dl);
    free(g_aw_dr);
    g_aw_score = g_aw_dl = g_aw_dr = 0;
    g_aw_sec = 0;
    g_aw_n = 0;
    g_aw_ok = 0;
}

static int key_at(const char *line, const char *key, const char **val) {
    size_t n = strlen(key);
    while (*line == ' ' || *line == '\t') line++;
    if (strncasecmp(line, key, n) != 0) return 0;
    *val = line + n;
    return 1;
}

static int floats_in(const char *p, float *out, int max) {
    int n = 0;
    while (*p && *p != '(' && *p != '-' && (*p < '0' || *p > '9') && *p != '.') p++;
    if (*p == '(') p++;
    while (n < max && *p) {
        char *end;
        float f = strtof(p, &end);
        if (end == p) break;
        out[n++] = f;
        p = end;
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == ')') break;
    }
    return n;
}

/* The AIW beside the GDB: per waypoint (each wp_pos opens one, as track.c counts them) wp_dwidth and wp_score; header
   keys ultracarefulyellow, SafetyCarReleaseDist, AIDraftStickiness, lap_length, and [Features] pitlanes. */
static int g_aw_pitlanes = 1;
static void aiw_lines(void) {
    char path[PATH_CAP], dir[PATH_CAP], name[96];
    uint8_t *text = 0;
    size_t size = 0;
    const char *p, *slash;
    char *dot;
    int n = track_line_count(), count = 0, cap, in_wp = 0;
    aiw_free();
    g_aw_L = 0;
    g_ucy = 0;
    g_sc_rel[0] = 0.85f;
    g_sc_rel[1] = 0.95f;
    g_draft_stick = 4.0f;
    g_aw_pitlanes = 1;
    if (n <= 0 || !g_gdb_path[0]) return;
    parent_of(g_gdb_path, dir, sizeof(dir));
    slash = strrchr(g_gdb_path, '/');
    str_copy(name, sizeof(name), slash ? slash + 1 : g_gdb_path);
    dot = strrchr(name, '.');
    if (dot) *dot = 0;
    if (strlen(name) + 5 >= sizeof(name)) return;
    strcat(name, ".aiw");
    if (!find_ci(dir, name, path, sizeof(path)) || !read_file(path, &text, &size) || !text) return;
    text = xrealloc(text, size + 1);
    {
        /* NUL bytes in the header comment (twelve installed AIW) read as blanks, as track.c reads them. */
        size_t k;
        for (k = 0; k < size; k++) {
            if (!text[k]) text[k] = ' ';
        }
    }
    text[size] = 0;
    cap = n + 1;
    g_aw_score = calloc((size_t)cap, sizeof(float));
    g_aw_sec = calloc((size_t)cap, 1);
    g_aw_dl = calloc((size_t)cap, sizeof(float));
    g_aw_dr = calloc((size_t)cap, sizeof(float));
    if (!g_aw_score || !g_aw_sec || !g_aw_dl || !g_aw_dr) {
        free(text);
        aiw_free();
        return;
    }
    p = (const char *)text;
    while (*p) {
        char line[256];
        const char *v;
        float f[4];
        size_t k = 0;
        int cur = count - 1;
        while (*p && *p != '\n' && *p != '\r') {
            if (k + 1 < sizeof(line)) line[k++] = *p;
            p++;
        }
        while (*p == '\n' || *p == '\r') p++;
        line[k] = 0;
        if (line[0] == '[') {
            in_wp = strncasecmp(line, "[Waypoint]", 10) == 0;
            continue;
        }
        if (!in_wp) {
            /* [Features] pitlanes: how many pit lanes the AIW has (the second lane's branch 2 then counts beside the
               main line and the first lane where the AI reset looks for the car's place, sub_41AEE0 as a landmark). */
            if (key_at(line, "pitlanes=", &v) && floats_in(v, f, 1) == 1) g_aw_pitlanes = file_ftoi(f[0]);
            continue;
        }
        if (key_at(line, "wp_pos=", &v)) {
            count++;
            if (count > n) break;
            continue;
        }
        if (count == 0) {
            if (key_at(line, "ultracarefulyellow=", &v) && floats_in(v, f, 1) == 1) g_ucy = f[0] != 0;
            if (key_at(line, "SafetyCarReleaseDist=", &v) && floats_in(v, f, 2) == 2) {
                if (f[0] >= 0 && f[0] <= 1.0f && f[1] >= 0 && f[1] <= 1.0f) {
                    g_sc_rel[0] = f[0];
                    g_sc_rel[1] = f[1];
                }
            }
            if (key_at(line, "AIDraftStickiness=", &v) && floats_in(v, f, 1) == 1) g_draft_stick = f[0];
            if (key_at(line, "lap_length=", &v) && floats_in(v, f, 1) == 1) g_aw_L = f[0];
            continue;
        }
        if (cur < 0 || cur >= n) continue;
        if (key_at(line, "wp_dwidth=", &v) && floats_in(v, f, 2) == 2) {
            g_aw_dl[cur] = f[0];
            g_aw_dr[cur] = f[1];
        } else if (key_at(line, "wp_score=", &v) && floats_in(v, f, 2) == 2) {
            g_aw_sec[cur] = (unsigned char)(f[0] < 0 ? 0 : f[0] > 2 ? 2 : f[0]);
            g_aw_score[cur] = f[1];
        }
    }
    free(text);
    if (count == n) {
        g_aw_n = n;
        g_aw_ok = 1;
    }
    if (!g_aw_ok) aiw_free();
}

static float line_lat(const TrackPoint *p, int mode) {
    if (mode == 1 || mode == 7) return p->in_lat;
    if (mode == 2 || mode == 9) return p->out_lat;
    if (mode == 6) return p->in_lat - 3.5f;
    if (mode == 10) return p->out_lat + 3.5f;
    if (mode == 5) return p->in_lat - 6.5f;
    if (mode == 11) return p->dry - 3.5f;
    /* 12, the safety car's: inside + 1.75 m, or the dry line with ultracarefulyellow. */
    if (mode == 12) return g_ucy ? p->dry : p->in_lat + 1.75f;
    return p->dry;
}

/* ---- Speed: rFactor's performance tables, waypoint profile and live braking walk ---- */

/* One vehicle of the field: what the AI reads from its files (HDV, engine, setup) and builds from them (tables,
   waypoint speed profile, fuel plan, size). Index = the physics definition (0 the player's vehicle: AI cars of
   the player's vehicle are copies of the player's car, as before). AV is the vehicle of the car being driven. One
   per physics definition of the session (PHYS_DEF_MAX: the player's and one for every other car of the game's slots),
   made when a car first takes it. */
#define AI_VEH_MAX PHYS_DEF_MAX
typedef struct AiVeh {
    int on;
    void *tmpl;              /* the car the bots of this vehicle are planted from */
    int body;                /* spin body its wheels came from */
    float top, wb, lock, spin;
    float aim[8];
    float *lim;
    int lim_n;
    int passes;
    float fuel_mult, fill, insert, remove, cap;
    float corner_use, brake_use;
    float q, k, burn;
    float burn1;             /* the AI's consumption factor without AI Power Calibration's strength: the player's car */
    float fuel_rand, fuel_conc, tire4, tire_rand, tire_conc;
    int rules;
    float rp, rt;
    float len, wid;
    PerfT perf;
    float brake_power, brake_grip;
    float vmin;              /* slowest corner of the main line */
    float *walk_v;           /* speed the last braking walk expects at each waypoint */
    float box_lo[3], box_hi[3], cg[3];
    int box;                 /* feeler box known (car contacts) */
    int limiter;             /* the engine has SpeedLimiter */
    float idle, rev, down_delay; /* idle rpm, rev limit, DownshiftDelay: the monitor's sound of the car */
    float up, rev_logic;         /* its upshift point and RevLimitLogic, rpm (the HUD's gear colour, the RPM LEDs) */
    float even, spring, damp;    /* AIEvenSuspension, AISpringRate, AIDamperSlow + AIDamperFast (each car takes them) */
    /* Pit crew of the AI (spec_stands 3.8, [PITMENU]): the wheels its tyre lines change, DamagedTiresOnly, the Damage
       options, TireTime[0] (two tyres), DamageTime and the wing replacement times. */
    int tire_mask, damaged_only, dmg_opts;
    int tire_menu;           /* its tyre lines: 1 all four, 2 front pair, 4 rear pair, 8 left pair, 16 right pair, 32 << w wheel w */
    float tire2, dmg_t[4], fwing_t, rwing_t;
    /* ~AI Weather Tyre Stops (the port's): the compounds the game's preparation takes on a dry and on a wet track
       (phys_ai_compound_for at 0 and 1), and each compound of its TBC: its AI grip D and H (phys_compound_ai_grip) and
       whether its name is one of the game's rain compounds; with ~Slicks In The Wet, its wheels' grips and slicks
       (phys_compound_slick_grip; sw 0 without a slick or with the choice off). */
    int cmp_dry, cmp_wet, ncmp;
    struct AiCmp {
        float d, h, cold;
        int rain;
        int sw, sw_s[4];
        float sw_g[4][4];
        char name[32];       /* the journal's */
    } *cmp;
    char note[1024];         /* the test log's line on it (ai_vehicle_line) */
} AiVeh;
static AiVeh g_veh0;
static AiVeh *g_veh[AI_VEH_MAX] = {&g_veh0};
static AiVeh *AV = &g_veh0;
/* Tables in use: the car's own once it has built them, else its vehicle's. */
static PerfT *PT = &g_veh0.perf;

static void av_set(AiVeh *v) {
    AV = v;
    PT = &v->perf;
}

static void veh_defaults(AiVeh *v) {
    memset(v, 0, sizeof(*v));
    v->corner_use = 1.0f;
    v->brake_use = 1.0f;
    v->fuel_rand = 2.0f;
    v->fuel_conc = 1.0f;
    v->tire4 = 5.5f;
    v->tire_rand = 2.0f;
    v->tire_conc = 1.0f;
    v->rp = 500.0f;
    v->rt = 60.0f;
    v->burn = 1.0f;
    v->len = 4.5f;
    v->wid = 1.8f;
    v->brake_power = 0.98f;
    v->brake_grip = 0.9725f;
    v->vmin = 10.0f;
}

static AiVeh *veh_of(const Bot *b) {
    int v = b ? b->veh : 0;
    if (v < 0 || v >= AI_VEH_MAX || !g_veh[v] || !g_veh[v]->on) v = 0;
    return g_veh[v];
}

/* An AI car's place, world: the position of its 40 Hz object (+0x2898), its CG, from its pose. The readers of a car's
   place take it: the lap distances (sub_595A30, sub_595920, sub_4840F0: the order, the files, the safety car, the
   flags), the blue flag's radius (sub_46B7D0), the steward's and the incidents' latitude. */
static void bot_point(const Bot *b, float out[3]) {
    const float *l = veh_of(b)->cg;
    int k;
    for (k = 0; k < 3; k++) out[k] = b->pos[k] + b->rot[k] * l[0] + b->rot[3 + k] * l[1] + b->rot[6 + k] * l[2];
}

/* The car's vehicle becomes the current one (for the helpers that read AV), with the car's tables, and is returned. */
static AiVeh *veh_sel(const Bot *b) {
    AV = veh_of(b);
    PT = (b && b->perf.ok) ? (PerfT *)&b->perf : &AV->perf;
    return AV;
}
static float g_pl_ep;         /* the player's expected speed */
static float g_pl_vprev[3];   /* the player's velocity at the last tick */
static float g_pl_gacc[3];    /* the player's acceleration of the last tick (velocity change / dt), world */
static float g_pl_tok;        /* last clock the player was over 0.8 of their expected speed (or 40 m/s) */
/* The corner speed's geometry of each waypoint (sub_41C290 as a landmark, spec_ai_physics 15), per line s (0 the dry
   line's point E, 1 the inside, 2 the outside): the lateral curvature (port sign: toward +latitude; the game counts it
   the other way), the vertical curvature (a crest > 0) and gravity in the point's frame (across, port sign; along the
   ground's normal; along the line, > 0 on a climb); the AI grip of the ground under the point (0.65 Dry + 0.35 of its
   material), one field for the three lines; the ground triangle the point's probes found last (the hint of its next
   probe). Kept while the AIW is loaded, like the game's waypoint fields: the line adjustment and the builds of the speed
   profiles rewrite them, the wet line does not. */
static float *g_kap[3], *g_kv[3], *g_glat[3], *g_gn[3], *g_glong[3], *g_grip;
static int *g_ctri;
static unsigned g_curv_serial;
static int g_curv_n;
/* The game's lap estimate exists (AIW +0x1B8 > 0, set by the first build after the AIW was read): a build then does the
   dry line's point only. */
static int g_lap_known;
static float *g_len3;
/* The racing line's turning radius at each point, the game's third pass (sub_432BC0, its +0x108; spec_ai_physics 13):
   made when the AIW is read and by the wet line's passes, not by the builds. */
static float *g_rad;
/* Port: a stamp per waypoint, new each time its geometry changes (the corner speed cache's key); the clock never goes
   back, so a stamp is never seen twice. */
static unsigned *g_geo_stamp, g_geo_clock, g_perf_ver;
static int g_geo_n;

/* rFactor's table read (sub_597580, and the same code inline in sub_598D90, sub_59A3F0 and sub_59A920; spec_ai_physics
   35): s = scale x, the segment k the game's conversion of s - 0.5 to an integer (sub_433340: the x87's integer store,
   to the nearest, ties to even), that is the segment that holds s; at most 13, the last one extrapolating without bound;
   below 0 the first value. Until 23 November 2026 the port took that conversion for a truncation (k = trunc(s - 0.5)):
   each segment served half a step past its end, the tables read on the chord of the segment below wherever s was in
   the first half of its segment. */
static float tab_read(const float *t, float scale, float x) {
    float s = scale * x;
    int k = (int)lrintf(s - 0.5f);
    if (k < 0) return t[0];
    if (k >= 14) k = 13;
    return t[k] + (s - (float)k) * (t[k + 1] - t[k]);
}

/* The braking walk's environment (port; PORTING "Cost of the simulation"): the car's tables and its live C_L', which
   the helpers below otherwise take from PT and g_cl_live, and the corner speed cache's counters (cv_cached). The
   braking walk runs with its own, on the steps' thread or ahead on a worker (walk_ahead_*); the other callers through
   the wrappers, with the globals. The same operations either way. */
typedef struct WalkEnv {
    const PerfT *pt;
    int cl_on;
    float cl;
    unsigned ver; /* the tables' version as the walk took them (a cache entry is kept under it) */
    unsigned hits, miss, checked, bad;
    int check_left; /* reads still to check against corner_v (the steps' thread only) */
} WalkEnv;

static void env_now(WalkEnv *e);

static float e_dec_read(const WalkEnv *E, float v) {
    float s = v / 3.0f;
    int k;
    if (!(s > 0)) return E->pt->dec[0];
    k = (int)s;
    if (k >= 31) return E->pt->dec[31];
    return E->pt->dec[k] + (s - (float)k) * (E->pt->dec[k + 1] - E->pt->dec[k]);
}

static float geo_gn(int i, int s) { return i >= 0 && i < g_curv_n ? g_gn[s][i] : -9.81f; }
static float geo_kv(int i, int s) { return i >= 0 && i < g_curv_n ? g_kv[s][i] : 0; }
static float geo_glat(int i, int s) { return i >= 0 && i < g_curv_n ? g_glat[s][i] : 0; }
static float geo_glong(int i) { return i >= 0 && i < g_curv_n ? g_glong[0][i] : 0; }
static float geo_grip(int i) { return i >= 0 && i < g_curv_n ? g_grip[i] : 1.0f; }

/* The downforce the corner speed, the braking and the drive read: the tables' (the preparation's), or during a car's
   braking walk its C_L' of the last pass, which a wake lowers (sub_59A3F0 as a landmark, +0x37FC; spec_ai_physics 16). */
static int g_cl_live_on;
static float g_cl_live;

static float e_cl_now(const WalkEnv *E) {
    return E->cl_on ? E->cl : E->pt->cl;
}

/* Total vertical load at v on waypoint i, line s: downforce plus weight, a crest unloading, a dip loading. */
static float e_load_at(const WalkEnv *E, float v, int i, int s) {
    return e_cl_now(E) * v * v - E->pt->m * (geo_gn(i, s) + geo_kv(i, s) * v * v);
}

static float load_at(float v, int i, int s) {
    WalkEnv e;
    env_now(&e);
    return e_load_at(&e, v, i, s);
}

/* Lateral capacity minus the demand m (v^2 kappa - banking), the capacity with the speed factor and the ground's grip
   (sub_59A3F0 as a landmark): table B (the left wheels unloaded) for a demand below 0 in the game's sign, C (the left
   wheels loaded) otherwise. The game's sign is the opposite of the port's (kappa and the banking are counted toward
   +latitude here, toward the right of the line in the game, spec_ai_physics 15.1): a right-hand corner, which loads the
   left wheels, is a demand of the game's sign >= 0 and reads C. Until 23 November 2026 the port read B for its own
   demand below 0, that is B in the right-hand corners and C in the left-hand ones, the opposite of the game (no
   difference on a car whose left and right wheels are alike; spec_ai_physics 35). */
static float e_vc_margin(const WalkEnv *E, float v, float kap, int i, int s) {
    float f = geo_grip(i) * E->pt->se / (v + E->pt->se) * perf_slick(E->pt, v), y = E->pt->m * (v * v * kap - geo_glat(i, s));
    return tab_read(y > 0 ? E->pt->latb : E->pt->lat, E->pt->sl, e_load_at(E, v, i, s)) * f - fabsf(y);
}

/* Corner speed on line s: start from the curvature table (124 at most) in a +-4 m/s window, slide it by 16 m/s
   until the margin changes sign, then interpolate. 128 when nothing limits (a straight). */
static float e_corner_v(const WalkEnv *E, float kap, int i, int s) {
    float v0 = tab_read(E->pt->v, E->pt->sk, fabsf(kap)), lo, hi, flo, fhi;
    int guard;
    if (v0 > 124.0f) v0 = 124.0f;
    if (v0 < 4.0f) {
        lo = 0;
        hi = 8.0f;
    } else {
        lo = v0 - 4.0f;
        hi = v0 + 4.0f;
    }
    for (guard = 0; guard < 24; guard++) {
        flo = e_vc_margin(E, lo, kap, i, s);
        fhi = e_vc_margin(E, hi, kap, i, s);
        if (flo == 0 || fhi == 0 || (flo > 0) != (fhi > 0)) {
            if (flo == fhi) return 0.5f * (lo + hi);
            return lo + flo / (flo - fhi) * (hi - lo);
        }
        if (flo > 0) {
            if (fhi > flo || hi >= 128.0f) return 128.0f;
            lo = hi;
            hi = sim_fminf(hi + 16.0f, 128.0f);
        } else if (fhi > flo) {
            if (hi >= 128.0f) return 128.0f;
            hi = sim_fminf(hi + 16.0f, 128.0f);
        } else {
            if (lo <= 0) return 0;
            hi = lo;
            lo = sim_fmaxf(lo - 16.0f, 0);
        }
    }
    return 0.5f * (lo + hi);
}

static float corner_v(float kap, int i, int s) {
    WalkEnv e;
    env_now(&e);
    return e_corner_v(&e, kap, i, s);
}

/* corner_v(kap, i, s) with the tables E->pt, through the car's cache (CvEntry). The first 4096 hits of a run are
   checked against corner_v itself (the "prof ai:" line: hits, misses, checked, differing); the counts go to E, added
   to the run's by the caller. */
static unsigned g_cv_hits, g_cv_miss, g_cv_checked, g_cv_bad;

static float e_cv_cached(WalkEnv *E, CvEntry *cache, float kap, int i, int s) {
    union {
        float f;
        unsigned u;
    } k, cl;
    CvEntry *e;
    if (i < 0 || i >= g_geo_n || !g_geo_stamp) return e_corner_v(E, kap, i, s);
    k.f = kap;
    cl.f = e_cl_now(E);
    e = &cache[i & (CV_CACHE - 1)];
    if (e->wp == i && e->side == s && e->kap == k.u && e->cl == cl.u && e->pt == E->pt && e->ver == E->ver && e->geo == g_geo_stamp[i]) {
        E->hits++;
        if (E->check_left > 0) {
            union {
                float f;
                unsigned u;
            } a, b;
            a.f = e_corner_v(E, kap, i, s);
            b.f = e->v;
            E->check_left--;
            E->checked++;
            if (a.u != b.u) E->bad++;
        }
        return e->v;
    }
    E->miss++;
    e->v = e_corner_v(E, kap, i, s);
    e->wp = i;
    e->side = s;
    e->cl = cl.u;
    e->kap = k.u;
    e->pt = E->pt;
    e->ver = E->ver;
    e->geo = g_geo_stamp[i];
    return e->v;
}

/* Deceleration available at v (the dry line's geometry): the tyres' braking left on the friction ellipse after the
   corner, or the brakes, whichever is less, plus drag and the climb (gravity along the line, sub_59A800 as a landmark). */
static float e_decel_at(const WalkEnv *E, float v, float kap, int i) {
    const PerfT *pt = E->pt;
    float L = e_load_at(E, v, i, 0), s = geo_grip(i) * pt->se / (v + pt->se) * perf_slick(pt, v), c = tab_read(pt->lat, pt->sl, L) * s;
    float y = fabsf(pt->m * (v * v * kap - geo_glat(i, 0))), adh = 0, d;
    if (y < c && c > 0) adh = tab_read(pt->a, pt->sl, L) * s * sqrtf(1.0f - (y / c) * (y / c)) / pt->m;
    d = e_dec_read(E, v);
    return (adh < d ? adh : d) + pt->kt * v * v / pt->m + geo_glong(i);
}

static float decel_at(float v, float kap, int i) {
    WalkEnv e;
    env_now(&e);
    return e_decel_at(&e, v, kap, i);
}

/* The environment of the globals: PT and g_cl_live as they stand. */
static void env_now(WalkEnv *e) {
    memset(e, 0, sizeof(*e));
    e->pt = PT;
    e->ver = PT->ver;
    e->cl_on = g_cl_live_on;
    e->cl = g_cl_live;
}

/* Acceleration available at v: drive grip left after the corner or the engine in the AI's gear (cut when
   the corner takes grip), less rolling, drag, 0.03 of the side force and the climb (sub_59A920 as a landmark). */
static float accel_at(float v, float kap, int i) {
    float L = load_at(v, i, 0), s = geo_grip(i) * PT->se / (v + PT->se) * perf_slick(PT, v), c = tab_read(PT->lat, PT->sl, L) * s;
    float y = fabsf(PT->m * (v * v * kap - geo_glat(i, 0))), k = 0, adh, mot;
    if (y < c && c > 0) k = sqrtf(c * c - y * y) / c;
    adh = tab_read(PT->d, PT->sl, L) * k * s / PT->m;
    mot = phys_ai_engine_accel(v);
    if (k < 1.0f) mot *= 0.6f + 0.4f * sqrtf(k);
    return (adh < mot ? adh : mot) - (PT->rc * 0.25f * L + PT->fr) / (PT->rbar > 0.05f ? PT->rbar : 0.05f) / PT->m - PT->kd * v * v / PT->m -
           0.03f * y / PT->m - geo_glong(i);
}

/* Curvature table entry: from 0, steps of 128, 64 ... 0.5 m/s up while the capacity covers the demand,
   down otherwise, then a secant on capacity / demand toward 1 over the last two tries: the last one is the speed the
   step of 0.5 reached (sub_598D90 as a landmark: the search stops only once the step left is under 0.4; until 22
   November 2026 the port stopped before trying that speed, its secant over the two tries before it). */
static float table_ratio(float v, float kap) {
    float L = PT->cl * v * v + 9.81f * PT->m, s = PT->se / (v + PT->se) * perf_slick(PT, v), dem = PT->m * v * v * kap;
    float b = tab_read(PT->latb, PT->sl, L) * s, c = tab_read(PT->lat, PT->sl, L) * s;
    /* The larger of the two sides' capacities (sub_598D90). */
    if (!(dem > 0)) return 1024.0f;
    return (b > c ? b : c) / dem;
}

static float table_speed(float kap) {
    float v = 0, step = 128.0f, v1 = 0, r1 = 0, v2 = 0, r2 = 0, c;
    int n = 0;
    for (;;) {
        float r = table_ratio(v, kap);
        v1 = v2;
        r1 = r2;
        v2 = v;
        r2 = r;
        n++;
        if (step < 0.4f) break;
        v += r >= 1.0f ? step : -step;
        step *= 0.5f;
    }
    c = (n >= 2 && r1 != r2) ? (1.0f - r2) / (r1 - r2) : 0;
    if (c < -1.0f) c = -1.0f;
    if (c > 2.0f) c = 2.0f;
    v = v2 + c * (v1 - v2);
    return v > 0 ? v : 0;
}

/* Builds tables t from the loaded car (the table reads go to t meanwhile), scaled as the game scales them before the
   curvature table (spec_hdvkeys, AI Max Load, step 3). Race mode: the vehicle AV's usage fractions, A x Brake_Grip, B
   and C x Corner_Grip, D x 0.97, decelerations x Brake_Power. Reference mode, the one of the waypoint profile the game
   builds for the player's vehicle (Brake Help): A x 0.95, B and C x 0.93, D x 0.96, decelerations x 0.94, the grips
   divided by the strength S they were scaled with (the caller sets the skill to 1). */
static void perf_build_mode(PerfT *t, int reference) {
    float lmax = phys_hdv("GENERAL", "AITableParams", 0, -1.0f), rmin = phys_hdv("GENERAL", "AITableParams", 1, -1.0f);
    int k;
    PT = t;
    if (!(lmax > 0)) lmax = settings_value("AI Max Load", 40000.0f);
    if (!(rmin > 0)) rmin = settings_value("AI Min Radius", 20.0f);
    if (!(lmax > 0.1f)) lmax = 40000.0f;
    if (!(rmin > 0.1f)) rmin = 20.0f;
    t->sl = 14.0f / lmax;
    t->sk = 14.0f * rmin;
    t->m = phys_ai_mass();
    t->cl = phys_ai_lift();
    t->kd = phys_ai_drag();
    t->kt = phys_ai_table_drag();
    t->se = phys_ai_se();
    phys_ai_roll_parts(&t->rc, &t->fr, &t->rbar);
    t->drive = phys_ai_drive();
    t->sw_on = phys_ai_slick_tables(&t->sw_w, t->sw_g, t->sw_s);
    for (k = 0; k < 15; k++) {
        float A, B, C, D;
        phys_ai_caps_bc((float)k * lmax / 14.0f, &A, &B, &C, &D);
        if (reference) {
            t->a[k] = A * 0.95f;
            t->latb[k] = B * 0.93f;
            t->lat[k] = C * 0.93f;
            t->d[k] = D * 0.96f;
        } else {
            t->a[k] = A * AV->brake_grip;
            t->latb[k] = B * AV->corner_use;
            t->lat[k] = C * AV->corner_use;
            t->d[k] = D * 0.97f;
        }
    }
    for (k = 0; k < 32; k++) t->dec[k] = phys_ai_brake_power(3.0f * (float)k) * (reference ? 0.94f : AV->brake_power);
    for (k = 0; k < 15; k++) t->v[k] = table_speed((float)k / (14.0f * rmin));
    /* Last, as the game ends the build of the tables: the maximum power over the mass of the car as it is now. */
    t->pw = phys_power_weight();
    t->ok = 1;
    t->ver = ++g_perf_ver;
}

static void perf_build(PerfT *t) {
    perf_build_mode(t, 0);
}

/* Curvature of the circle through the origin, (a1, a2) and (a3, a4) (sub_41A620 as a landmark): 0 when a2 is 0 or
   equals a4, when the three points are in line, or when the centre is the origin. */
static float circle_curv(double a1, double a2, double a3, double a4) {
    double e1 = a1 * a1 + a2 * a2, e2 = a3 * a3 + a4 * a4, det, h, k, r;
    if (a2 == 0 || a4 == a2) return 0;
    det = 4.0 * (a1 * a4 - a2 * a3);
    if (det == 0) return 0;
    h = 2.0 * (e1 * a4 - a2 * e2) / det;
    k = 2.0 * (a1 * e2 - a3 * e1) / det;
    r = sqrt(h * h + k * k);
    return r != 0 ? (float)(1.0 / r) : 0.0f;
}

static void curv_free(void) {
    int s;
    for (s = 0; s < 3; s++) {
        free(g_kap[s]);
        free(g_kv[s]);
        free(g_glat[s]);
        free(g_gn[s]);
        free(g_glong[s]);
        g_kap[s] = g_kv[s] = g_glat[s] = g_gn[s] = g_glong[s] = 0;
    }
    free(g_grip);
    free(g_ctri);
    free(g_rad);
    g_grip = g_rad = 0;
    g_ctri = 0;
    g_curv_n = 0;
}

/* E's latitude at waypoint j (from wp_pos): the dry line's (the builds put E there first, sub_41E7A0 as a landmark), or
   the wet blend of the moment (blend: the geometry made when the AIW is read, sub_41E420). */
static float curv_e(int j, int blend) {
    TrackPoint q;
    if (blend && g_wlam_on && j >= 0 && j < g_wlam_n) return g_wlam[j];
    return track_line(j, &q) ? q.dry : 0;
}

/* The point of line s at waypoint j for the geometry below (sub_432760 as a landmark): E at latitude e (from wp_pos),
   the inside or outside from it (track.c: a locked line where the file put it, an unlocked one from E). The adjustment's
   try: point mv's line ml (0 E, 1 a locked inside) at mlat. */
static int curv_line_pt(int j, int s, float e, int mv, int ml, float mlat, float out[3]) {
    TrackPoint q;
    float lat;
    if (j == mv && ml == 0) e = mlat;
    if (!track_line_at(j, e, &q)) return 0;
    lat = s == 0 ? e : s == 1 ? ((j == mv && ml == 1 && (q.locked & 1)) ? mlat : q.in_lat) : q.out_lat;
    out[0] = q.x + q.px * (lat - e);
    out[1] = q.y + q.py * (lat - e);
    out[2] = q.z + q.pz * (lat - e);
    return 1;
}

/* The corner speed's geometry of waypoint i (sub_41C290 as a landmark, spec_ai_physics 15), for its first `lines` lines
   (1: E; 2: and the inside; 3: and the outside). E's values are first put back to none (no curvature, gravity straight
   down, grip 1); the waypoint needs a previous and a next point (the last point of a pit lane before the track takes the
   track's point it joins as its middle). For each line, the three line points are put on the ground (the game's probe
   from the point, 1 m up, each waypoint's last triangle tried first); the middle one gives the ground's normal n, unless
   probes 0.71 m away on either side of the chord (prev - next) find a normal 8 degrees or more off: then n is the sum of
   the two most upright of those two normals and the normal of the plane through the three ground points. In the frame
   L = n x chord (across), n, F = L x n (along), the circles through the three points give the lateral curvature (in the
   plane across, > 0 toward L when the neighbours lie on L's side) and the vertical one (in the plane along n, > 0 for a
   crest), and gravity's three components; the grip is that of the middle point's ground, the last line's. A line whose
   probe finds no ground is left as it was. blend, mv, ml, mlat: curv_e and curv_line_pt. */
static void curv_point(int i, int lines, int blend, int mv, int ml, float mlat) {
    TrackPoint p, q;
    int ip, in, cen = i, s;
    if (i < 0 || i >= g_curv_n || !track_line(i, &p)) return;
    g_kap[0][i] = 0;
    g_kv[0][i] = 0;
    g_glat[0][i] = 0;
    g_gn[0][i] = -9.81f;
    g_glong[0][i] = 0;
    g_grip[i] = 1.0f;
    if (g_geo_stamp && i < g_geo_n) g_geo_stamp[i] = ++g_geo_clock;
    ip = p.prev;
    in = p.next;
    if (ip < 0 || in < 0 || ip >= g_curv_n || in >= g_curv_n) return;
    if (p.branch == 1 && track_line(in, &q) && q.branch == 0) {
        ip = i;
        cen = in;
        in = q.next;
        if (in < 0 || in >= g_curv_n) return;
    }
    for (s = 0; s < lines && s < 3; s++) {
        float P0[3], P1[3], P2[3], n[3], c[3], L[3], F[3], d0[3], d2[3], h, cc, ll, hq, hx, hz, u, w;
        float lat0, nrm0, lon0, lat2, nrm2, lon2, kv, kl;
        const TrackTerrain *ter = 0;
        if (!curv_line_pt(ip, s, curv_e(ip, blend), mv, ml, mlat, P0) || !curv_line_pt(cen, s, curv_e(cen, blend), mv, ml, mlat, P1) ||
            !curv_line_pt(in, s, curv_e(in, blend), mv, ml, mlat, P2))
            continue;
        if (!track_ground_mt(P0[0], P0[1], P0[2], 1.0f, &g_ctri[ip], &h, 0, 0)) continue;
        P0[1] = h;
        if (!track_ground_mt(P1[0], P1[1], P1[2], 1.0f, &g_ctri[cen], &h, n, &ter)) continue;
        P1[1] = h;
        if (!track_ground_mt(P2[0], P2[1], P2[2], 1.0f, &g_ctri[in], &h, 0, 0)) continue;
        P2[1] = h;
        c[0] = P0[0] - P2[0];
        c[1] = P0[1] - P2[1];
        c[2] = P0[2] - P2[2];
        cc = c[1] * c[1] + c[2] * c[2] + c[0] * c[0];
        if (cc == 0) continue;
        hq = 0.5f / sqrtf(cc);
        hx = c[0] * hq;
        hz = c[2] * hq;
        u = hz + hx;
        w = hx - hz;
        {
            float A[3], B[3], nA[3], nB[3], ha, hb;
            int ta = g_ctri[cen], tb = g_ctri[cen];
            A[0] = P1[0] - w;
            A[1] = P1[1];
            A[2] = P1[2] - u;
            B[0] = P1[0] - u;
            B[1] = P1[1];
            B[2] = P1[2] + w;
            if (track_ground_mt(A[0], A[1], A[2], 1.0f, &ta, &ha, nA, 0) && track_ground_mt(B[0], B[1], B[2], 1.0f, &tb, &hb, nB, 0) &&
                (nA[0] * n[0] + nA[1] * n[1] + nA[2] * n[2] < 0.99f || nB[1] * n[1] + nB[2] * n[2] + nB[0] * n[0] < 0.99f)) {
                float a[3], b[3], v[3][3], pl, t;
                int x, y, z;
                a[0] = A[0] - P1[0];
                a[1] = ha - P1[1];
                a[2] = A[2] - P1[2];
                b[0] = B[0] - P1[0];
                b[1] = hb - P1[1];
                b[2] = B[2] - P1[2];
                v[2][0] = a[1] * b[2] - a[2] * b[1];
                v[2][1] = a[2] * b[0] - a[0] * b[2];
                v[2][2] = a[0] * b[1] - a[1] * b[0];
                pl = sqrtf(v[2][2] * v[2][2] + v[2][1] * v[2][1] + v[2][0] * v[2][0]);
                if (pl > 0) {
                    pl = 1.0f / pl;
                    v[2][0] *= pl;
                    v[2][1] *= pl;
                    v[2][2] *= pl;
                    for (z = 0; z < 3; z++) {
                        v[0][z] = nA[z];
                        v[1][z] = nB[z];
                    }
                    /* The three normals by their upward part, smallest first; the two most upright are summed. */
                    for (x = 0; x < 2; x++)
                        for (y = x + 1; y < 3; y++)
                            if (v[y][1] < v[x][1])
                                for (z = 0; z < 3; z++) {
                                    t = v[x][z];
                                    v[x][z] = v[y][z];
                                    v[y][z] = t;
                                }
                    for (z = 0; z < 3; z++) n[z] = v[2][z] + v[1][z];
                    pl = 1.0f / sqrtf(n[1] * n[1] + n[2] * n[2] + n[0] * n[0]);
                    n[0] *= pl;
                    n[1] *= pl;
                    n[2] *= pl;
                }
            }
        }
        L[0] = n[1] * c[2] - n[2] * c[1];
        L[1] = n[2] * c[0] - n[0] * c[2];
        L[2] = n[0] * c[1] - n[1] * c[0];
        ll = L[0] * L[0] + L[1] * L[1] + L[2] * L[2];
        if (ll == 0) continue;
        ll = 1.0f / sqrtf(ll);
        L[0] *= ll;
        L[1] *= ll;
        L[2] *= ll;
        F[0] = L[1] * n[2] - L[2] * n[1];
        F[1] = L[2] * n[0] - L[0] * n[2];
        F[2] = L[0] * n[1] - L[1] * n[0];
        g_grip[i] = ter ? 0.65f * ter->dry + 0.35f : 1.0f;
        d0[0] = P0[0] - P1[0];
        d0[1] = P0[1] - P1[1];
        d0[2] = P0[2] - P1[2];
        d2[0] = P2[0] - P1[0];
        d2[1] = P2[1] - P1[1];
        d2[2] = P2[2] - P1[2];
        lat0 = L[2] * d0[2] + L[1] * d0[1] + L[0] * d0[0];
        nrm0 = n[2] * d0[2] + n[1] * d0[1] + n[0] * d0[0];
        lon0 = F[0] * d0[0] + F[1] * d0[1] + F[2] * d0[2];
        lat2 = L[2] * d2[2] + L[1] * d2[1] + L[0] * d2[0];
        nrm2 = n[2] * d2[2] + n[1] * d2[1] + n[0] * d2[0];
        lon2 = F[0] * d2[0] + F[1] * d2[1] + F[2] * d2[2];
        kv = circle_curv(nrm0, lon0, nrm2, lon2);
        if (nrm0 + nrm2 > 0) kv = -kv;
        kl = circle_curv(lat0, lon0, lat2, lon2);
        if (lat0 + lat2 < 0) kl = -kl;
        g_kap[s][i] = -kl;
        g_kv[s][i] = kv;
        g_glat[s][i] = 9.81f * L[1];
        g_gn[s][i] = -9.81f * n[1];
        g_glong[s][i] = -9.81f * F[1];
    }
}

static void wp_dir(int w, const TrackPoint *p, float u[3]);

/* The racing line's turning radius at point i (sub_432BC0 as a landmark, spec_ai_physics 13): the lines through the line
   points E of i and of its next point, each across that point's direction (+0xF0, horizontal), meet at P; the radius is
   the shorter of P's distances to the two points. 999999 when the lines are parallel, 0 when the point is its own next. */
static float line_radius(int i, const TrackPoint *p) {
    TrackPoint q;
    float ui[3], uj[3], n1x, n1z, n2x, n2z, cr, t, s, px, pz, a, b;
    if (p->next < 0 || !wp_line(p->next, &q)) return 999999.0f;
    if (p->next == i) return 0;
    wp_dir(i, p, ui);
    wp_dir(p->next, &q, uj);
    n1x = -ui[2];
    n1z = ui[0];
    n2x = -uj[2];
    n2z = uj[0];
    cr = uj[2] * ui[0] + uj[0] * n1x;
    if (cr > -0.00001f && cr < 0.00001f) return 999999.0f;
    if (n2x == 0) n2x = 0.0000099999997f;
    s = n2z / n2x;
    t = (s * q.x + p->z - q.z - s * p->x) / (s * n1x - n1z);
    px = n1x * t + p->x;
    pz = n1z * t + p->z;
    a = sqrtf((px - q.x) * (px - q.x) + (pz - q.z) * (pz - q.z));
    b = sqrtf((px - p->x) * (px - p->x) + (pz - p->z) * (pz - p->z));
    return b < a ? b : a;
}

/* When the AIW has been read (sub_41E420 as a landmark): the geometry of the three lines of every point and the third
   pass, on the line of the moment; no lap estimate yet. Kept as long as the AIW. */
static void curv_room(int n) {
    unsigned serial = track_lines_serial();
    int s, i;
    if (g_curv_n == n && g_curv_serial == serial && g_kap[0]) return;
    curv_free();
    if (n <= 0) return;
    for (s = 0; s < 3; s++) {
        g_kap[s] = xmalloc(sizeof(float) * (size_t)n);
        g_kv[s] = xmalloc(sizeof(float) * (size_t)n);
        g_glat[s] = xmalloc(sizeof(float) * (size_t)n);
        g_gn[s] = xmalloc(sizeof(float) * (size_t)n);
        g_glong[s] = xmalloc(sizeof(float) * (size_t)n);
        for (i = 0; i < n; i++) {
            g_kap[s][i] = g_kv[s][i] = g_glat[s][i] = g_glong[s][i] = 0;
            g_gn[s][i] = -9.81f;
        }
    }
    g_grip = xmalloc(sizeof(float) * (size_t)n);
    g_rad = xmalloc(sizeof(float) * (size_t)n);
    g_ctri = xmalloc(sizeof(int) * (size_t)n);
    memset(g_ctri, 0, sizeof(int) * (size_t)n);
    g_curv_n = n;
    g_curv_serial = serial;
    g_lap_known = 0;
    for (i = 0; i < n; i++) {
        TrackPoint p;
        g_grip[i] = 1.0f;
        g_rad[i] = wp_line(i, &p) ? line_radius(i, &p) : 999999.0f;
    }
    for (i = 0; i < n; i++) curv_point(i, 3, 1, -1, 0, 0);
}

/* A waypoint's line segment: its 3D length to the next point (sub_4327A0 as a landmark), and a new stamp. */
static void geo_lens(int i) {
    TrackPoint p, c;
    if (g_geo_stamp) g_geo_stamp[i] = ++g_geo_clock;
    g_len3[i] = 0;
    if (wp_line(i, &p) && p.next >= 0 && wp_line(p.next, &c)) {
        float dx = c.x - p.x, dy = c.y - p.y, dz = c.z - p.z;
        g_len3[i] = sqrtf(dx * dx + dy * dy + dz * dz);
    }
}

/* One waypoint of the wet line's second pass (spec_meteo 6.2, 20 points a frame): its segment and the third pass's
   radius. Its corner geometry stays (the game does not make it again for the wet line). */
static void geo_point(int i) {
    TrackPoint p;
    geo_lens(i);
    if (g_rad && i < g_curv_n) g_rad[i] = wp_line(i, &p) ? line_radius(i, &p) : 999999.0f;
}

/* Each waypoint's distance along its pit lane (the game's waypoint +0x8C, set once after the AIW's load, sub_41BC60): 0
   on the main loop; on a lane (a branch 1 to pitlanes that a main point links to) 0 at that linked first point, then
   the previous point's plus its line segment, point after point while the next one's previous is this one (the lane's
   last point, whose next is back on the main loop, keeps 0). The game gives a stall stub the mean of the two lane points
   around it; the port reads the distance only for a stall waypoint without a link (approach_stall), never a stub's.
   The stall's approach takes the difference of the stall waypoint's and the car's waypoint's (sub_431E90). */
static float *g_lane_d;

static void lane_dist_build(int n) {
    int i, lanes = track_pitlanes();
    free(g_lane_d);
    g_lane_d = n > 0 ? xmalloc(sizeof(float) * (size_t)n) : 0;
    if (!g_lane_d) return;
    for (i = 0; i < n; i++) g_lane_d[i] = 0;
    for (i = 0; i < n; i++) {
        TrackPoint p, l, v, q;
        int first, cur, guard = 0;
        if (!wp_line(i, &p) || p.branch != 0 || p.link < 0 || p.link >= n || !wp_line(p.link, &l)) continue;
        if (l.branch < 1 || l.branch > lanes) continue;
        first = p.link;
        g_lane_d[first] = 0;
        for (cur = l.next; cur >= 0 && cur < n && cur != first && guard++ < n && wp_line(cur, &v);) {
            if (v.next < 0 || v.next >= n || !wp_line(v.next, &q) || q.prev != cur || v.prev < 0 || v.prev >= n) break;
            g_lane_d[cur] = g_lane_d[v.prev] + g_len3[v.prev];
            cur = v.next;
        }
    }
}

static float lane_d(int w) {
    return g_lane_d && w >= 0 && w < g_geo_n ? g_lane_d[w] : 0;
}

/* The session's segments, and the corner geometry when the AIW is new. */
static void geo_build(int n) {
    int i;
    free(g_len3);
    free(g_geo_stamp);
    g_len3 = 0;
    g_geo_stamp = 0;
    g_geo_n = 0;
    if (n <= 0) {
        curv_free();
        return;
    }
    g_len3 = xmalloc(sizeof(float) * (size_t)n);
    g_geo_stamp = xmalloc(sizeof(unsigned) * (size_t)n);
    g_geo_n = n;
    curv_room(n);
    for (i = 0; i < n; i++) geo_lens(i);
    lane_dist_build(n);
}

/* The line adjustment (sub_41E7A0 as a landmark, spec_ai_physics 15) with the tables PT of the vehicle being built: for
   each pass Auto Line Smooth asks (bit 1 the dry line, bit 2 the inside), the main loop's points that have a previous
   and a next point, slowest first (the point's corner speed on that line), each tried from -4.5 to +4.5 cm around where
   it is, by 1 cm; a try is kept when the lowest corner speed of the point and its two neighbours beats the best so far
   (the point as it is first). An unlocked inside cannot move (the game rebuilds it from E at each try). The moves stay
   while the AIW is loaded (track_line_move). Returns the number of points moved. */
static int line_smooth(void) {
    int bits = (int)settings_value("Auto Line Smooth", 1.0f), n = g_curv_n, pass, moved = 0;
    float *key;
    int *ord;
    if (n <= 0 || !(bits & 3)) return 0;
    key = xmalloc(sizeof(float) * (size_t)n);
    ord = xmalloc(sizeof(int) * (size_t)n);
    for (pass = 1; pass <= 2; pass++) {
        int sl = pass - 1, cnt = 0, i, k;
        if (!(bits & pass)) continue;
        for (i = 0; i < n; i++) {
            TrackPoint p;
            float v;
            if (!track_line(i, &p) || p.branch != 0 || p.prev < 0 || p.next < 0) continue;
            /* (the game makes the two neighbours' geometry again too; nothing of theirs is read here) */
            curv_point(i, pass, 0, -1, 0, 0);
            v = corner_v(g_kap[sl][i], i, sl);
            for (k = 0; k < cnt && v > key[k]; k++) {
            }
            memmove(key + k + 1, key + k, sizeof(float) * (size_t)(cnt - k));
            memmove(ord + k + 1, ord + k, sizeof(int) * (size_t)(cnt - k));
            key[k] = v;
            ord[k] = i;
            cnt++;
        }
        for (k = 0; k < cnt; k++) {
            TrackPoint p;
            int i = ord[k], ip, in;
            float m0, lat0, best, t, hi, va, vb, vc;
            if (!track_line(i, &p) || (sl == 1 && !(p.locked & 1))) continue;
            ip = p.prev;
            in = p.next;
            curv_point(i, pass, 0, -1, 0, 0);
            curv_point(ip, pass, 0, -1, 0, 0);
            curv_point(in, pass, 0, -1, 0, 0);
            va = corner_v(g_kap[sl][i], i, sl);
            vb = corner_v(g_kap[sl][ip], ip, sl);
            vc = corner_v(g_kap[sl][in], in, sl);
            m0 = vb < vc ? vb : vc;
            if (va < m0) m0 = va;
            lat0 = sl ? p.in_lat : p.dry;
            best = lat0;
            t = (float)((double)lat0 - (double)0.045f);
            hi = (float)((double)lat0 + (double)0.05f);
            if (hi > t) {
                for (;;) {
                    float m;
                    double nx;
                    curv_point(i, pass, 0, i, sl, t);
                    curv_point(ip, pass, 0, i, sl, t);
                    curv_point(in, pass, 0, i, sl, t);
                    va = corner_v(g_kap[sl][i], i, sl);
                    vb = corner_v(g_kap[sl][ip], ip, sl);
                    vc = corner_v(g_kap[sl][in], in, sl);
                    m = vb < vc ? vb : vc;
                    if (va < m) m = va;
                    if (m0 < m) {
                        m0 = m;
                        best = t;
                    }
                    nx = (double)t + (double)0.01f;
                    if ((double)hi <= nx) break;
                    t = (float)nx;
                }
            }
            if (best != lat0 && track_line_move(i, sl, best)) moved++;
        }
    }
    free(key);
    free(ord);
    return moved;
}

/* The lines' part of a build of a speed profile (sub_41F0F0 as a landmark), with the tables PT: the line adjustment,
   then every point's corner geometry on the dry line (its three lines while the game has no lap estimate), then the
   wet blend, the segments and the free road on the moved lines. The third pass's radius stays. */
static unsigned g_ls_builds, g_ls_moved;
static uint64_t g_ls_us;

static void lines_build(void) {
    uint64_t t0 = prof_now();
    int n = g_curv_n, i;
    if (n <= 0 || n != track_line_count()) return;
    g_ls_moved += (unsigned)line_smooth();
    for (i = 0; i < n; i++) curv_point(i, g_lap_known ? 1 : 3, 0, -1, 0, 0);
    g_lap_known = 1;
    if (g_wlam && g_wlam_n == n)
        for (i = 0; i < n; i++) wet_lat_point(i);
    if (g_len3 && g_geo_n == n)
        for (i = 0; i < n; i++) geo_lens(i);
    if (g_free && g_free_n == n)
        for (i = 0; i < n; i++) free_point(i);
    g_ls_builds++;
    g_ls_us += prof_now() - t0;
}

/* The profile's backward pass (spec_speed 3.2, step 2) on the speeds v of the n waypoints: from every waypoint back
   over the previous ones, Heun steps over the 3D segment with the deceleration of the earlier point on its dry-line
   curvature; it stops where the speed reached is not lower than the one the earlier point holds. */
static void brake_back(float *v_wp, int n) {
    int i;
    for (i = 0; i < n; i++) {
        int cur = i, guard = 0;
        while (guard++ < n) {
            TrackPoint p, q;
            int prev;
            float v, ds, d0, vm, d1, vn;
            if (!wp_line(cur, &p) || p.prev < 0 || p.prev >= n) break;
            prev = p.prev;
            if (!wp_line(prev, &q) || q.next != cur) break;
            v = v_wp[cur];
            ds = g_len3[prev];
            if (!(v > 0.1f) || !(ds > 0.01f)) break;
            d0 = decel_at(v, g_kap[0][prev], prev);
            vm = v + 0.5f * d0 * ds / v;
            if (!(vm > 0.1f)) break;
            d1 = decel_at(vm, g_kap[0][prev], prev);
            vn = v + d1 * ds / vm;
            if (!(vn > 0) || vn > v_wp[prev]) break;
            v_wp[prev] = vn;
            cur = prev;
        }
    }
}

/* Waypoint profile (dry line): each point's corner speed, then braking back from every point and
   accelerating forward from every point (Heun steps over the 3D segment), the lower kept. The slowest
   corner of the main line is V_min. */
static void bake_profile(void);

/* While the session loads its vehicles (ai_start), each vehicle's build moves the lines first, as the game builds a
   profile for each vehicle type of the session (sub_428730 as a landmark; its static flag allows one pass a load). */
static int g_build_lines;

static void bake_speeds(void) {
    int n = track_line_count();
    free(AV->lim);
    free(g_lim_in);
    free(g_lim_out);
    AV->lim = g_lim_in = g_lim_out = 0;
    AV->lim_n = 0;
    if (n <= 0) return;
    perf_build(&AV->perf);
    if (g_geo_n != n) geo_build(n);
    if (g_build_lines) lines_build();
    bake_profile();
}

/* The profile of the current vehicle from its tables and the line's geometry (bake_speeds, and again once the wet
   line has moved). */
static void bake_profile(void) {
    int n = track_line_count(), i;
    free(AV->lim);
    free(g_lim_in);
    free(g_lim_out);
    AV->lim = g_lim_in = g_lim_out = 0;
    AV->lim_n = 0;
    if (n <= 0 || g_geo_n != n) return;
    AV->lim = xmalloc(sizeof(float) * (size_t)n);
    AV->lim_n = n;
    free(AV->walk_v);
    AV->walk_v = xmalloc(sizeof(float) * (size_t)n);
    AV->vmin = 1.0e9f;
    for (i = 0; i < n; i++) {
        TrackPoint p;
        AV->lim[i] = corner_v(g_kap[0][i], i, 0);
        if (wp_line(i, &p) && p.branch == 0 && AV->lim[i] < AV->vmin) AV->vmin = AV->lim[i];
    }
    if (!(AV->vmin < 1.0e8f)) AV->vmin = 10.0f;
    for (i = 0; i < n; i++) AV->walk_v[i] = AV->lim[i];
    brake_back(AV->lim, n);
    for (i = 0; i < n; i++) {
        int cur = i, guard = 0;
        while (guard++ < n) {
            TrackPoint p, q;
            int nxt;
            float v, ds, a0, vm, a1, vn;
            if (!wp_line(cur, &p) || p.next < 0 || p.next >= n) break;
            nxt = p.next;
            if (!wp_line(nxt, &q) || q.prev != cur) break;
            v = AV->lim[cur];
            ds = g_len3[cur];
            if (!(v > 0.1f) || !(ds > 0.01f)) break;
            a0 = accel_at(v, g_kap[0][cur], cur);
            vm = v + 0.5f * a0 * ds / v;
            if (!(vm > 0.1f)) break;
            a1 = accel_at(vm, g_kap[0][cur], cur);
            vn = v + a1 * ds / vm;
            if (!(vn > 0) || vn >= AV->lim[nxt]) break;
            AV->lim[nxt] = vn;
            cur = nxt;
        }
    }
}

/* Once a frame: the next 20 waypoints of a recomputation in progress, or a new one when k moved by over 0.05. */
static void wet_line_step(void) {
    uint64_t t0;
    int i, end;
    if (!g_wlam || g_wlam_n != track_line_count()) return;
    if (!g_wpass && g_wki) {
        /* ~Dry Line: once a second, every waypoint's k from the surface; a new line when they moved by over 0.05 on
           average (the game's step on its one k: the four passes, a speed profile a frame, as often as the game's
           whole-track k would), from the readings of that second */
        double moved = 0.0;
        if (g_clock >= g_wk_t && g_clock < g_wk_t + 1.0f) return;
        g_wk_t = g_clock;
        g_wk = wet_k();
        for (i = 0; i < g_wlam_n; i++) {
            g_wkn[i] = wet_k_at(i);
            moved += (double)fabsf(g_wkn[i] - g_wki[i]);
        }
        if (!(g_wlam_n > 0 && moved > 0.05 * (double)g_wlam_n)) return;
        memcpy(g_wki, g_wkn, sizeof(float) * (size_t)g_wlam_n);
        g_wpass = 1;
        g_wpass_i = 0;
        g_wlam_on = 1;
    } else if (!g_wpass) {
        float k = wet_k();
        if (!(fabsf(k - g_wk) > 0.05f)) return;
        g_wk = k;
        g_wpass = 1;
        g_wpass_i = 0;
        g_wlam_on = 1;
    }
    t0 = prof_now();
    end = g_wpass_i + 20;
    if (g_wpass <= 3 && end > g_wlam_n) end = g_wlam_n;
    if (g_wpass == 1) {
        for (i = g_wpass_i; i < end; i++) wet_lat_point(i);
    } else if (g_wpass == 2) {
        if (g_geo_n == g_wlam_n)
            for (i = g_wpass_i; i < end; i++) geo_point(i);
    } else if (g_wpass == 3) {
        for (i = g_wpass_i; i < end; i++) free_point(i);
    } else {
        /* The speed profile of one vehicle a frame, from its tables and the new geometry. */
        AiVeh *was = AV;
        PerfT *pt = PT;
        while (g_wpass_i < AI_VEH_MAX && (!g_veh[g_wpass_i] || !g_veh[g_wpass_i]->on)) g_wpass_i++;
        if (g_wpass_i < AI_VEH_MAX) {
            av_set(g_veh[g_wpass_i]);
            bake_profile();
            AV = was;
            PT = pt;
        }
        end = g_wpass_i + 1;
    }
    g_wpass_i = end;
    if ((g_wpass <= 3 && g_wpass_i >= g_wlam_n) || (g_wpass == 4 && g_wpass_i >= AI_VEH_MAX)) {
        if (g_wpass == 1) {
            g_wlam_on = g_wk < 1.0f;
            for (i = 0; g_wki && i < g_wlam_n; i++) {
                if (g_wki[i] < 1.0f) g_wlam_on = 1;
            }
        }
        g_wpass = g_wpass == 4 ? 0 : g_wpass + 1;
        g_wpass_i = 0;
    }
    prof_add(PROF_AI_LINE, prof_now() - t0);
}


enum { REC_NONE, REC_BRAKE, REC_BACK, REC_UNSTICK, REC_STOP };

static float point_lat(const TrackPoint *p, const float *pos);
static void build_free(void);
static float unit_rand(void);

/* Marks left on waypoints by slow or stranded cars: a latitude band, the slowest marker's speed,
   who left it, and an expiry 0.25 s ahead that each new mark pushes back. */
static float *g_mk_lo, *g_mk_hi, *g_mk_v, *g_mk_until;
static int *g_mk_who;
static int g_mk_n;

static void marks_reset(void) {
    int n = track_line_count(), i;
    if (n != g_mk_n) {
        free(g_mk_lo); free(g_mk_hi); free(g_mk_v); free(g_mk_until); free(g_mk_who);
        g_mk_lo = g_mk_hi = g_mk_v = g_mk_until = 0;
        g_mk_who = 0;
        g_mk_n = 0;
        if (n <= 0) return;
        g_mk_lo = xmalloc(sizeof(float) * (size_t)n);
        g_mk_hi = xmalloc(sizeof(float) * (size_t)n);
        g_mk_v = xmalloc(sizeof(float) * (size_t)n);
        g_mk_until = xmalloc(sizeof(float) * (size_t)n);
        g_mk_who = xmalloc(sizeof(int) * (size_t)n);
        g_mk_n = n;
    }
    for (i = 0; i < g_mk_n; i++) {
        g_mk_until[i] = -1.0f;
        g_mk_gen++;
        g_mk_who[i] = -1;
    }
}

/* Half-band of a mark: the larger of the car's length and width. The length is the wheelbase plus
   overhangs (estimated, the body size is not exposed). */
static float car_span(void) {
    float len = AV->wb > 0.5f ? AV->wb + 1.6f : 4.5f;
    return len > 2.0f ? len : 2.0f;
}

/* A waypoint that can take a mark: not the wp_wpse point, whose speed pointer is the lane's Vp with an infinite deadline
   (sub_41CFE0); the game's posting (sub_4325A0) leaves such a point alone, whoever marks it. */
static int mark_open(int k) {
    TrackPoint p;
    return !(wp_line(k, &p) && p.wpse);
}

/* Mark the waypoint the car last passed (its current waypoint's previous, +0x194; sub_4237E0 at 0x42383C) with its
   latitude band and speed: the latitude of its CG (+0x2898) on its current waypoint, from that waypoint's line point
   (here taken to the marked waypoint's frame). A live mark from a faster car is widened and taken over; a live mark from
   a slower car keeps its speed. Until 19 November 2026 (evening) the port marked the waypoint after the current one, two
   waypoints ahead of the game's, with the latitude of the car's origin there (spec_formation_stop already noted the
   game's mark lies behind the car). */
static void post_mark(const Bot *b, int self) {
    TrackPoint p, n;
    float lc, w, v;
    int k;
    if (g_mk_n <= 0 || b->wp < 0 || !wp_line(b->wp, &p) || p.prev < 0 || p.prev >= g_mk_n || !wp_line(p.prev, &n) || n.wpse) return;
    k = p.prev;
    lc = point_lat(&p, b->cgw) - p.dry + n.dry;
    w = car_span();
    v = b->speed > 0 ? b->speed : 0;
    /* The poster reads the session's double (sub_4325A0): a mark is live while the clock is at or below its deadline,
       the new deadline the clock + 0.25 at 53 bits; the walk reads it with the controller's float (sub_429D50). */
    if (g_mk_until[k] >= g_clock_s) {
        if (v <= g_mk_v[k]) {
            /* A full-width mark (band inverted) stays full width. */
            if (g_mk_lo[k] <= g_mk_hi[k]) {
                if (lc - w < g_mk_lo[k]) g_mk_lo[k] = lc - w;
                if (lc + w > g_mk_hi[k]) g_mk_hi[k] = lc + w;
            }
            g_mk_v[k] = v;
            g_mk_who[k] = self;
        }
    } else {
        g_mk_lo[k] = lc - w;
        g_mk_hi[k] = lc + w;
        g_mk_v[k] = v;
        g_mk_who[k] = self;
    }
    g_mk_until[k] = g_clock_s + 0.25f;
    g_mk_gen++;
}

static float driver_strength(void) {
    float s = settings_value("AI Driver Strength", -1.0f);
    if (!(s >= 0)) s = settings_value("QUICK AI Driver Strength", -1.0f);
    if (!(s >= 0)) s = settings_value("MULTI AI Driver Strength", 90.0f);
    return s;
}

/* 70 is WorstAdjust, 100 is MidAdjust, and each point above 100 moves 5% toward BestAdjust. */
static float skill_scale(void) {
    TrackAi ai;
    float s, t;
    track_ai(&ai);
    s = driver_strength();
    if (s > 100.0f) {
        t = (s - 100.0f) * 0.05f;
        return (1.0f - t) * ai.mid + t * ai.best;
    }
    t = (s - 70.0f) * 0.033333335f;
    return (1.0f - t) * ai.worst + t * ai.mid;
}

static void load_params(void) {
    float mult;
    /* spec_stands 3.1: the HDV's AIFuelMult only when positive, else the PLR's AI Fuel Mult (0.99). */
    mult = phys_hdv("GENERAL", "AIFuelMult", 0, -1.0f);
    if (!(mult > 0)) mult = settings_value("AI Fuel Mult", 0.99f);
    AV->fuel_mult = mult;
    {
        PhysSetting *lock;
        float lwb, rwb, deg;
        lwb = phys_hdv("SUSPENSION", "LeftWheelBase", 0, 0);
        rwb = phys_hdv("SUSPENSION", "RightWheelBase", 0, 0);
        AV->wb = 0;
        if (lwb > 0.5f) AV->wb = lwb;
        if (rwb > 0.5f) AV->wb = AV->wb > 0.5f ? 0.5f * (AV->wb + rwb) : rwb;
        if (!(AV->wb > 0.5f)) {
            float cf[3], cr[3], rf = 0, rr = 0;
            if (spin_body_wheel_geom(AV->body, 0, cf, &rf) && spin_body_wheel_geom(AV->body, 2, cr, &rr)) AV->wb = fabsf(cf[2] - cr[2]);
        }
        lock = phys_setting_find("CONTROLS.SteerLock");
        deg = lock ? phys_setting_value(lock) : 15.0f;
        {
            /* The AI steers with the top of SteerLockRange, whatever the setup's lock. */
            float lo = phys_hdv("CONTROLS", "SteerLockRange", 0, 0), st = phys_hdv("CONTROLS", "SteerLockRange", 1, 0);
            float cnt = phys_hdv("CONTROLS", "SteerLockRange", 2, 0);
            if (lo + st * (cnt - 1.0f) > 1.0f) deg = lo + st * (cnt - 1.0f);
        }
        AV->lock = deg * 3.14159265f / 180.0f;
        if (!(AV->lock > 0.05f)) AV->lock = 15.0f * 3.14159265f / 180.0f;
        /* HDV constructor defaults: 2 passes, 0.03 rad/s (spec_ia_pneus 2). */
        AV->passes = (int)phys_hdv("GENERAL", "AIMinPassesPerTick", 0, 2.0f);
        if (AV->passes < 1) AV->passes = 1;
        if (AV->passes > 64) AV->passes = 64;
        AV->spin = phys_hdv("GENERAL", "AIRotationThreshold", 0, 0.03f);
        {
            static const float fb[8] = {10.0f, 35.0f, 45.0f, 60.0f, 70.0f, 1000.0f, 1000.0f, 1000.0f};
            int a;
            for (a = 0; a < 8; a++) AV->aim[a] = phys_hdv("GENERAL", "AIAimSpeedsPerWP", a, fb[a]);
        }
    }
    AV->top = phys_top_speed();
    if (AV->top < 12.0f) AV->top = 12.0f;
    {
        /* AIPerfUsage -1 means the PLR fraction. A missing key must not zero the tyre. */
        float bp = phys_hdv("GENERAL", "AIPerfUsage", 0, -1.0f);
        float bg = phys_hdv("GENERAL", "AIPerfUsage", 1, -1.0f);
        float cg = phys_hdv("GENERAL", "AIPerfUsage", 2, -1.0f);
        /* Missing keys take the HDV constructor's values (spec_ia_pneus 2): AIEvenSuspension 0.5, AISpringRate 0.4,
           AIDamperSlow 1.2, AIDamperFast 0.5 (every installed HDV writes all four). */
        float even = phys_hdv("GENERAL", "AIEvenSuspension", 0, 0.5f);
        float spring = phys_hdv("GENERAL", "AISpringRate", 0, 0.4f);
        float slow = phys_hdv("GENERAL", "AIDamperSlow", 0, 1.2f);
        float fast = phys_hdv("GENERAL", "AIDamperFast", 0, 0.5f);
        float damp;
        if (!(bp > 0.05f)) bp = settings_value("AI Brake_Power Usage", 0.98f);
        if (!(bg > 0.05f)) bg = settings_value("AI Brake_Grip Usage", 0.9725f);
        if (!(cg > 0.05f)) cg = settings_value("AI Corner_Grip Usage", 0.97f);
        if (!(bp > 0.05f)) bp = 0.98f;
        if (!(bg > 0.05f)) bg = 0.9725f;
        if (!(cg > 0.05f)) cg = 0.97f;
        AV->brake_use = bp * bg;
        AV->brake_power = bp;
        AV->brake_grip = bg;
        AV->corner_use = cg;
        damp = slow + fast;
        AV->even = even;
        AV->spring = spring;
        AV->damp = damp;
        /* On the loaded car for the tables; every car of the vehicle takes them when planted. */
        phys_ai_rates(even, spring, damp);
    }
    AV->cap = phys_fuel_capacity();
    /* [PITMENU] FuelTime defaults (12, 2, 1, 0.5, 1), as the player's crew (spec_stands 2.1). */
    AV->fill = phys_hdv("PITMENU", "FuelTime", 0, 12.0f);
    AV->insert = phys_hdv("PITMENU", "FuelTime", 2, 1.0f);
    AV->remove = phys_hdv("PITMENU", "FuelTime", 3, 0.5f);
    if (!(AV->fill > 0.1f)) AV->fill = 12.0f;
    AV->fuel_rand = phys_hdv("PITMENU", "FuelTime", 1, 2.0f);
    AV->fuel_conc = phys_hdv("PITMENU", "FuelTime", 4, 1.0f);
    AV->tire4 = phys_hdv("PITMENU", "TireTime", 1, 5.5f);
    AV->tire2 = phys_hdv("PITMENU", "TireTime", 0, 5.5f);
    AV->tire_rand = phys_hdv("PITMENU", "TireTime", 2, 2.0f);
    AV->tire_conc = phys_hdv("PITMENU", "TireTime", 3, 1.0f);
    {
        /* The crew's tyre lines (spec_stands 3.8): every group of tyres the [PITMENU] offers is set to "change", so
           its wheels are changed at each stop; DamagedTiresOnly keeps only the damaged ones. Damage: the options. */
        static const char *const ind = "IndividualTires";
        int m = 0, c, menu = 0;
        if (phys_hdv("PITMENU", "AllTires", 0, 0) > 0) m |= 15, menu |= 1;
        if (phys_hdv("PITMENU", "FrontRearTires", 0, 1.0f) > 0) m |= 3, menu |= 2;
        if (phys_hdv("PITMENU", "FrontRearTires", 1, 1.0f) > 0) m |= 12, menu |= 4;
        if (phys_hdv("PITMENU", "LeftRightTires", 0, 0) > 0) m |= 5, menu |= 8;
        if (phys_hdv("PITMENU", "LeftRightTires", 1, 0) > 0) m |= 10, menu |= 16;
        for (c = 0; c < 4; c++) {
            if (phys_hdv("PITMENU", ind, c, 0) > 0) m |= 1 << c, menu |= 32 << c;
        }
        AV->tire_mask = m;
        AV->tire_menu = menu;
        AV->damaged_only = phys_hdv("PITMENU", "DamagedTiresOnly", 0, 0) > 0;
        AV->dmg_opts = (int)phys_hdv("PITMENU", "Damage", 0, 1.0f);
        AV->dmg_t[0] = phys_hdv("PITMENU", "DamageTime", 0, 8.5f);
        AV->dmg_t[1] = phys_hdv("PITMENU", "DamageTime", 1, 1.0f);
        AV->dmg_t[2] = phys_hdv("PITMENU", "DamageTime", 2, 90.0f);
        AV->dmg_t[3] = phys_hdv("PITMENU", "DamageTime", 3, 1.0f);
        AV->fwing_t = phys_hdv("PITMENU", "FrontWingTime", 1, 8.0f);
        AV->rwing_t = phys_hdv("PITMENU", "RearWingTime", 1, 33.0f);
    }
    {
        /* ~AI Weather Tyre Stops: the compounds the game's preparation chooses (dry, wet) and every compound's AI grip,
           read once with the vehicle (weather_tyres reads them, never the physics). */
        int c, n = phys_compound_count();
        free(AV->cmp);
        AV->cmp = 0;
        AV->ncmp = 0;
        AV->cmp_dry = phys_ai_compound_for(0);
        AV->cmp_wet = phys_ai_compound_for(1.0f);
        if (n > 0) {
            AV->cmp = xmalloc(sizeof(*AV->cmp) * (size_t)n);
            AV->ncmp = n;
            for (c = 0; c < n; c++) {
                phys_compound_ai_grip(c, &AV->cmp[c].d, &AV->cmp[c].h, &AV->cmp[c].cold);
                AV->cmp[c].rain = phys_compound_rain(c);
                AV->cmp[c].sw = phys_compound_slick_grip(c, AV->cmp[c].sw_g, AV->cmp[c].sw_s);
                snprintf(AV->cmp[c].name, sizeof(AV->cmp[c].name), "%s", phys_compound_name(c));
            }
        }
    }
    AV->rules = (int)phys_hdv("GENERAL", "Rules", 0, 0);
    g_garage_depth = track_gdb_value("GarageDepth", 0);
    if (g_garage_depth < 0) g_garage_depth = 0;
    AV->rp = phys_hdv("GENERAL", "AISlipReaction", 0, 500.0f);
    AV->rt = phys_hdv("GENERAL", "AISlipReaction", 1, 60.0f);
    if (AV->rp < 1.0f) AV->rp = 1.0f;
    if (AV->rt < 1.0f) AV->rt = 1.0f;
    g_calib = (int)settings_value("AI Power Calibration", 7.0f);
    g_crash = (int)settings_value("CrashRecovery", 3.0f);
    g_removal = settings_value("Vehicle Removal", 30.0f);
    {
        TrackAi tl;
        float len = 0, wid = 0;
        track_ai(&tl);
        g_lines = tl.lines > 0 ? tl.lines : 1;
        g_pit_path = tl.pit_path;
        phys_body_span(&len, &wid);
        AV->len = len > 1.0f ? len : 4.5f;
        AV->wid = wid > 0.5f ? wid : 1.8f;
        AV->box = phys_box(AV->box_lo, AV->box_hi, AV->cg);
        AV->idle = phys_idle_rpm();
        AV->rev = phys_rev_limit();
        /* The engine's SpeedLimiter key: the rain light shown in the pit lane (sub_5960C0, spec_phares 3.4). */
        AV->limiter = phys_has_speed_limiter();
        AV->down_delay = phys_hdv("DRIVELINE", "DownshiftDelay", 0, 0.2f);
        /* Its upshift point: the HUD's gear of a watched car turns red above it (sub_51C120, spec_hud 5). */
        AV->up = phys_upshift_rpm();
        AV->rev_logic = phys_rev_logic();
    }
    {
        /* Litres per lap for the plan: FuelUse x consumption x FuelEstimate, at least 1 and 1.2 x the
           session multiplier. The consumption is the AI fuel multiplier (HDV if positive, else PLR),
           the GDB AIFuelMult, FuelConsumption, the session multiplier and, with bit 4 of AI Power
           Calibration, the strength scale to the 0.25. Laps per litre use the player estimate. */
        TrackAi ta;
        float use, est, cons, kappa = 1.0f, c, den;
        int cal = g_calib;
        track_ai(&ta);
        use = ta.fuel_use;
        /* Both keys live in the engine file (the HDV's [ENGINE] only names it): reading the HDV alone gave
           FuelConsumption 0, so the plan fell to its 1.2 L/lap floor (about a third of an AE86 at Barcelona) and
           the laps-per-litre estimate to "unknown". */
        est = phys_hdv("ENGINE", "FuelEstimate", 0, -1.0f);
        if (!(est > 0)) est = phys_engine("FuelEstimate", 0, 1.0f);
        cons = phys_hdv("ENGINE", "FuelConsumption", 0, 0);
        if (!(cons > 0)) cons = phys_engine("FuelConsumption", 0, 0);
        g_mf = settings_value("Fuel Consumption Multiplier", 1.0f);
        if (cal & 4) kappa = sim_powf(skill_scale() > 0 ? skill_scale() : 1.0f, 0.25f);
        c = AV->fuel_mult * track_gdb_value("AIFuelMult", 1.0f) * cons * g_mf * kappa;
        AV->burn = AV->fuel_mult * track_gdb_value("AIFuelMult", 1.0f) * kappa;
        AV->burn1 = AV->fuel_mult * track_gdb_value("AIFuelMult", 1.0f);
        AV->q = use * c * est;
        if (AV->q < 1.0f) AV->q = 1.0f;
        if (AV->q < 1.2f * g_mf) AV->q = 1.2f * g_mf;
        den = track_gdb_value("PlayerFuelMult", 1.0f) * est * cons * use * g_mf;
        AV->k = den > 0 ? 1.0f / den : 0;
    }
        g_mistakes = settings_value("AI Mistakes", 0);
        if (g_mistakes < 0) g_mistakes = 0;
        if (g_mistakes > 10.0f) g_mistakes = 10.0f;
        phys_pace_skill(skill_scale());
        phys_ai_oval(track_is_oval());
        phys_gear_skill((g_calib & 2) ? skill_scale() : 1.0f);
        phys_power_skill((g_calib & 1) ? skill_scale() : 1.0f);
    bake_speeds();
    phys_gear_skill(1.0f);
    phys_power_skill(1.0f);
}

/* The braking speeds Brake Help reads (spec_aides 4.1): waypoint +0xD0, the backward pass of the speed profile
   (spec_speed 3.2, steps 1 and 2) on the dry line. The waypoints hold a single profile, the last one built: the game
   builds one per vehicle type in race mode when the session loads, then the player's vehicle's again, in reference
   mode, each time the player drives (sub_4BC3B0 -> sub_59D750 -> sub_41F0F0 as landmarks): that one is under the
   player's aid. Built from the live car, which must be the player's: the corner speed of each waypoint with the tables
   in reference mode, then the backward pass. The AI's own profiles (race mode, per vehicle) are left alone. */
static float *g_bh_v;
static int g_bh_n;
static PerfT g_bh_perf;
static void ref_build(const float *v_back, int n);

static void bh_free(void) {
    free(g_bh_v);
    g_bh_v = 0;
    g_bh_n = 0;
}

/* lines: the build moves the lines first (sub_59D750 -> sub_41F0F0 as landmarks); 0 the port's profile at the session's
   start, the lines left. */
static void bh_build(int lines) {
    PerfT *was = PT;
    int n = track_line_count(), i;
    bh_free();
    if (n <= 0) return;
    if (g_geo_n != n) geo_build(n);
    phys_pace_skill(1.0f);
    perf_build_mode(&g_bh_perf, 1);
    if (lines) lines_build();
    g_bh_v = xmalloc(sizeof(float) * (size_t)n);
    for (i = 0; i < n; i++) g_bh_v[i] = corner_v(g_kap[0][i], i, 0);
    brake_back(g_bh_v, n);
    g_bh_n = n;
    /* The rest of that profile (+0xD4, +0xD8): the steward's reference times (cut track, blue flag). */
    ref_build(g_bh_v, n);
    PT = was;
    phys_pace_skill(skill_scale());
}

/* The player getting in (race.c): the game builds the profile of the player's car again in reference mode, the lines'
   adjustment included (sub_4BC3B0 -> sub_59D750). */
void ai_brake_help_build(void) {
    bh_build(1);
}

float ai_brake_help_speed(int wp) {
    return (g_bh_v && wp >= 0 && wp < g_bh_n) ? g_bh_v[wp] : -1.0f;
}

static int g_form; /* (the formation, defined with it below) */

/* The branch a car of a race leaves its grid slot on (sub_4304B0 as a landmark: at a race's reset the AI's path is the
   start location, spec_nombre_adversaires 6.5): the pit lane when the field lines up on [ALTGRID], else the track. */
static int start_branch(void) {
    int loc = g_race.race ? track_start_loc() : 0;
    return loc > 0 ? loc : 0;
}

/* A car leaving its grid slot (the formation, the green): on the start branch; from the pit lane, as a car leaving
   its stall (out of the lane, then the track). */
static void leave_slot(Bot *b) {
    int br = start_branch();
    b->pit_mark = 0;
    if (br > 0) {
        b->wp = ahead_of(b, br);
        if (b->wp < 0) b->wp = nearest_branch(b->pos[0], b->pos[2], br);
        b->state = ST_PIT;
        b->lane_out = 0;
        b->outbound = 1;
        b->to_box = 0;
    } else {
        b->state = ST_TRACK;
        b->wp = ahead_of(b, 0);
    }
}

static void pull_car(Bot *b) {
    float steer[4], roll[4], off[4][3];
    int k;
    phys_pose(b->pos, b->rot);
    phys_player_shift(b->pl_shift);
    phys_ref_point(b->front_z, b->ref);
    phys_cg_world(b->cgw);
    phys_body(0, 0, b->vel);
    phys_shown_motion(b->show_v, b->show_w);
    b->yaw = sim_atan2f(b->rot[6], b->rot[8]);
    b->speed = phys_speed();
    b->mass = phys_ai_mass();
    phys_ai_coll_count(&b->ctest, &b->crec);
    b->fuel = phys_fuel();
    b->rpm = phys_rpm();
    b->gear = phys_gear();
    b->eng_dead = phys_engine_dead();
    {
        int wing;
        float susp;
        b->wheels_off = phys_damage_state(&wing, &susp);
    }
    phys_ai_tyres(b->tread, b->wg, b->warm, b->wpit);
    b->mech = phys_ai_mech(&b->dmg_x);
    phys_ai_mech_why(&b->mwhy);
    if ((int)(b - g_bot) == g_watched) {
        PhysProbe pr;
        phys_probe(&pr);
        b->water_c = pr.water_temp;
        b->oil_c = pr.oil_temp;
        b->oil_kpa = pr.oil_kpa;
        b->fuel_kpa = pr.fuel_kpa;
    }
    phys_wheels(steer, roll, off);
    phys_wheel_spin(b->wspin);
    b->tread_img = phys_tread_image();
    phys_tread_wheels(b->tread_w);
    b->steer = steer[0];
    b->roll = roll[0];
    for (k = 0; k < 4; k++) {
        b->wsteer[k] = steer[k];
        b->wroll[k] = roll[k];
        memcpy(b->woff[k], off[k], sizeof(off[k]));
    }
}

static void capture(Bot *b) {
    if (!g_bytes) g_bytes = phys_state_bytes();
    if (!b->car) b->car = xmalloc((size_t)g_bytes);
    phys_state_save(b->car);
    pull_car(b);
}

/* One settled copy of the car of its vehicle (the player's car for the player's vehicle), brakes on. */
static void plant(Bot *b) {
    AiVeh *const AV = veh_sel(b);
    PhysInput in;
    if (AV->tmpl) phys_state_load(AV->tmpl);
    else if (g_hold) phys_state_load(g_hold);
    /* AI Power Calibration: gearing with bit 2, full-throttle torque with bit 1. */
    phys_gear_skill((g_calib & 2) ? skill_scale() : 1.0f);
    phys_power_skill((g_calib & 1) ? skill_scale() : 1.0f);
    /* Launch rpm and clutch rate drawn once per car (sub_5A1630): the shared table's next u, then its next nu. */
    {
        float lu = particles_u(), lnu = particles_nu();
        phys_ai_launch(lu, lnu);
    }
    /* Its vehicle's AI suspension, and new tyres (the game mounts them when it prepares an AI car: tread 1, cold). */
    phys_ai_rates(AV->even, AV->spring, AV->damp);
    phys_new_tyres(15);
    b->perf.ok = 0;
    b->perf_ref = 0;
    b->draft = -1;
    b->pref = 8;
    b->pref_next = 0;
    /* The placement's line (sub_4304B0): the dry line 8, no fade. Until 21 November 2026 choose_line set it at once in
       any state; it now leaves the line of a car off the main loop as it is. The safety car placed at its place has it
       too (sub_5B2910 -> sub_47FA60 -> sub_4304B0); it takes its line 12 when it is called out (sc_activate). */
    b->line = 8;
    b->fade_w = 0;
    /* The approach's stall distance 0 (sub_4304B0, 0x43087A). */
    b->stall_d = 0;
    /* The slip reaction's 50 N deadline (+0x3E6C) at -1 (sub_4304B0): not frozen. */
    b->slip_until = -1.0f;
    /* The last instant above its line speed's 0.8 (+0x57E4) at 0 (sub_4304B0, with the expected speed +0x5AAC). */
    b->ok_t = 0;
    phys_place_aiw(b->pos, b->yaw, b->front_z);
    b->place_t = g_clock;
    memset(&in, 0, sizeof(in));
    in.brake = 1.0f;
    in.select_gear = 0;
    /* Settled alone: not against the list given to another car's step, where it would meet itself. */
    phys_set_rivals(0, 0);
    phys_set_pass_front(b->front_z);
    phys_step_ai(&in, 1.0f / 60.0f, AV->passes > 0 ? AV->passes : 1);
    phys_halt();
    capture(b);
}

static void form_reset(void);
static void season_plan_read(void);
static void lines_find(void);
static void bot_line_init(Bot *b);

static void vehs_free(void) {
    int v;
    for (v = 0; v < AI_VEH_MAX; v++) {
        AiVeh *e = g_veh[v];
        if (!e) continue;
        free(e->lim);
        free(e->walk_v);
        free(e->cmp);
        if (e->tmpl && e->tmpl != g_hold) free(e->tmpl);
        veh_defaults(e);
        if (v > 0) {
            free(e);
            g_veh[v] = 0;
        }
    }
    av_set(&g_veh0);
    bh_free();
}

/* The game's general pass driven by the player's step (spec_contact 16.1, phys_set_general_pass): while the player's
   car steps, the AI ticks at the player's 9th steps, all cars then running their passes in the game's order with the
   player's among them; ai_update keeps its arguments for those ticks (the frame's, a frame old) and counts what they
   advanced. */
static struct {
    int set, release, pit_open, has_pos, ticked;
    float pit_vp, pos[3], speed, t_last;
    double clock;
} g_hk;

void ai_reset(void) {
    int i;
    g_hk.set = 0;
    for (i = 0; i < g_cap; i++) {
        free(g_bot[i].car);
        g_bot[i].car = 0;
    }
    /* The player's car driven by the AI: its bot and its copy go with the session (race.c gave the car back first). */
    free(g_bot[PL_ID].car);
    g_bot[PL_ID].car = 0;
    ai_player_session();
    g_sec_next = 0;
    g_disc_next = 0;
    vehs_free();
    g_count = 0;
    g_run = 0;
    g_slumps = 0;
    g_order_race = 0;
    g_field = 0;
    g_ai_flag = 0;
    g_start_done = 0;
    form_reset();
}

void ai_set_race(const AiRace *r) {
    if (r) g_race = *r;
}

/* The game's rule (spec_nombre_adversaires 1): 103 opponents at most; the port's ~Max Opponents on the console. */
int ai_opponents_max(void) {
    int port = (int)port_value(PORT_MAX_OPPONENTS);
    return port > 0 && port < GAME_OPPONENTS_MAX ? port : GAME_OPPONENTS_MAX;
}

int ai_capacity(void) {
    return g_bot != g_bot0 ? g_cap : ai_opponents_max();
}

int ai_checkered(void) {
    return g_ai_flag;
}

static float unit_jitter(const char *s) {
    unsigned h = 2166136261u;
    for (; s && *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return (float)(h % 10000u) / 9999.0f;
}

static int name_has(const char *name, const char *token) {
    size_t n = token ? strlen(token) : 0;
    const char *p;
    if (n < 4 || !name) return 0;
    for (p = name; *p; p++) {
        if (strncasecmp(p, token, n) == 0) return 1;
    }
    return 0;
}

static int header_matches(const char *text, const char *driver) {
    char buf[160];
    char *t;
    size_t i = 0;
    if (!text || !driver || !driver[0]) return 0;
    while (text[i] && text[i] != '\n' && text[i] != '\r' && text[i] != '{' && i + 1 < sizeof(buf)) {
        buf[i] = text[i];
        i++;
    }
    buf[i] = 0;
    for (t = buf; *t;) {
        char *start;
        while (*t == ' ' || *t == '/' || *t == '\t') t++;
        if (!*t) break;
        start = t;
        while (*t && *t != ' ' && *t != '/' && *t != '\t') t++;
        if (*t) *t++ = 0;
        if (name_has(driver, start)) return 1;
    }
    return 0;
}

static int talent_folder(char *out, size_t cap) {
    char cur[320], up[320], gd[PATH_CAP];
    int n;
    if (g_count <= 0 || !g_bot[0].veh_dir[0]) return 0;
    str_copy(cur, sizeof(cur), g_bot[0].veh_dir);
    for (n = 0; n < 8 && cur[0]; n++) {
        if (find_ci(cur, "Talent", out, cap)) return 1;
        if (find_ci(cur, "GameData", gd, sizeof(gd)) && find_ci(gd, "Talent", out, cap)) return 1;
        parent_of(cur, up, sizeof(up));
        if (!up[0] || strcasecmp(up, cur) == 0) break;
        str_copy(cur, sizeof(cur), up);
    }
    return 0;
}

/* (AI Realism + 1) / 2, then never under 0.01. The game has no "AI Aggression" key; AI Realism defaults to 0.5. */
static void scale_aggression(void) {
    float scale = (settings_value("AI Realism", 0.5f) + 1.0f) * 0.5f;
    int i;
    for (i = 0; i < g_count; i++) {
        if (!(g_bot[i].aggr > 0)) g_bot[i].aggr = 1.0f;
        g_bot[i].aggr *= scale;
        if (g_bot[i].aggr < 0.01f) g_bot[i].aggr = 0.01f;
    }
}

/* After the talent files: PLR aggression scale, MinRacingSkill pulled toward 1 as AI Limiter falls,
   and the running pace starting on its target with no slump. */
static void finish_talent(void) {
    int i;
    scale_aggression();
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        b->min_skill = b->min_skill * g_limiter + 1.0f - g_limiter;
        b->pace_now = b->pace;
        b->slump = 0;
        b->form_next = 0;
    }
    g_slumps = 0;
}

/* One race form check (every 5 s). place is 1 for the leader, field the cars in the order. */
static void form_check(Bot *b, int place, int field) {
    float n = (float)field, share, chance, room, top;
    if (field < 4) {
        b->pace_now = b->pace;
        return;
    }
    share = (float)place / n;
    if (b->slump > 0) {
        float floor_pace = b->pace * (share + (1.0f - share) * b->min_skill);
        b->pace_now -= b->slump;
        if (b->pace_now <= floor_pace) {
            b->pace_now = floor_pace;
            b->slump = 0;
            if (g_slumps > 0) g_slumps--;
        }
        return;
    }
    if (g_limiter > 0.1f) {
        if (place <= 1) {
            /* The leader eases off, never more than 0.05 under the target. */
            float low = b->pace - 0.05f;
            b->pace_now -= 0.01f;
            if (b->pace_now < low) b->pace_now = low;
        } else {
            /* The others climb back toward a little over their target. */
            top = b->pace + 0.02f;
            if (top > 1.0f) top = 1.0f;
            b->pace_now += b->form_step;
            if (b->pace_now > top) b->pace_now = top;
        }
    }
    /* Slumps hit the front of the field most and get rarer as more of them run. */
    room = (n - (float)g_slumps) / n;
    chance = room * room * ((n - (float)place) / n) * ((n - (float)place) / n) * 0.05f;
    if ((float)(game_rand() % 1000) * 0.001f < chance) {
        g_slumps++;
        b->slump = b->form_step;
    }
}

void ai_set_order(int race, const int *place, int count, int field) {
    int i;
    g_order_race = race;
    g_field = field;
    for (i = 0; i < GAME_OPPONENTS_MAX; i++) g_place[i] = (place && i < count) ? place[i] : 0;
}

/* One talent file read for bot b, when its header names b's driver (sp its Speed, 100 without). */
static void talent_file(Bot *b, const char *data, float sp, const TrackAi *ai) {
    const char *ag, *co;
    float raw, skill, pace, jit;
    if (!header_matches((char *)data, b->name)) return;
    jit = unit_jitter(b->name) * 0.33333334f * 0.05f;
    raw = sp * 0.01f + jit;
    skill = raw < 0 ? 0 : (raw > 1.0f ? 1.0f : raw);
    b->skill = skill;
    pace = 1.0f - (1.0f - skill) * ai->range;
    if (pace > 1.0f) pace = 1.0f;
    if (pace < 0) pace = 0;
    b->pace = pace;
    ag = strstr(data, "Aggression=");
    if (ag) {
        raw = (float)atof(ag + 11) * 0.01f + jit;
        if (raw < 0) raw = 0;
        if (raw > 1.0f) raw = 1.0f;
        b->aggr = raw * 0.95f;
    }
    co = strstr(data, "Composure=");
    if (co) {
        b->composure = (float)atof(co + 10);
        b->form_step = b->composure * 0.0001f;
    }
    co = strstr(data, "MinRacingSkill=");
    if (co) b->min_skill = (float)atof(co + 15) * 0.01f;
    co = strstr(data, "Crash=");
    if (co) b->crash = (float)atof(co + 6);
    co = strstr(data, "CompletedLaps=");
    if (co) b->done_laps = (float)atof(co + 14);
}

/* The talent of the player's car when the AI drives it (spec_controle_ia 4.2, sub_428B90 as a landmark): the file of
   its driver (the player's name) if one names it, else the defaults; then the PLR's scales as for the field. */
static void talent_player(Bot *b) {
    char folder[PATH_CAP], path[PATH_CAP];
    PlatDirEntry ent;
    TrackAi ai;
    int fd;
    float scale = (settings_value("AI Realism", 0.5f) + 1.0f) * 0.5f, lim = settings_value("AI Limiter", 1.0f);
    track_ai(&ai);
    b->pace = 1.0f;
    b->aggr = 1.0f;
    b->composure = 0;
    b->min_skill = 0.88f;
    b->form_step = 0.005f;
    b->crash = 0;
    b->done_laps = 90.0f;
    b->skill = 1.0f;
    if (settings_value("Autocalibrate AI Mode", 0) != 0) {
        /* sub_428B90 jumps to its end (spec_petits_systemes 2): no file, no scale. */
        b->pace_now = b->pace;
        b->slump = 0;
        return;
    }
    if (talent_folder(folder, sizeof(folder)) && (fd = plat_dir_open(folder)) >= 0) {
        memset(&ent, 0, sizeof(ent));
        while (plat_dir_read(fd, &ent) > 0) {
            uint8_t *data = 0;
            size_t size = 0, nlen = strlen(ent.name);
            if (!ent.st.is_dir && nlen >= 5 && strcasecmp(ent.name + nlen - 4, ".rcd") == 0 && find_ci(folder, ent.name, path, sizeof(path)) &&
                read_file(path, &data, &size) && data) {
                const char *speed = strstr((char *)data, "Speed=");
                talent_file(b, (const char *)data, speed ? (float)atof(speed + 6) : 100.0f, &ai);
            }
            free(data);
            memset(&ent, 0, sizeof(ent));
        }
        plat_dir_close(fd);
    }
    if (!(b->aggr > 0)) b->aggr = 1.0f;
    b->aggr *= scale;
    if (b->aggr < 0.01f) b->aggr = 0.01f;
    b->min_skill = b->min_skill * lim + 1.0f - lim;
    b->pace_now = b->pace;
    b->slump = 0;
}

/* Speed from the talent block, then 1 - (1 - speed) * AIRange, capped at 1. No block leaves the speed at 1.
   Aggression is the same 0..1 clamp times 0.95. Composure is the raw talent number. */
static void apply_talent(void) {
    char folder[PATH_CAP], path[PATH_CAP];
    int fd;
    PlatDirEntry ent;
    TrackAi ai;
    int i;
    track_ai(&ai);
    g_limiter = settings_value("AI Limiter", 1.0f);
    for (i = 0; i < g_count; i++) {
        g_bot[i].pace = 1.0f;
        g_bot[i].aggr = 1.0f;
        g_bot[i].composure = 0;
        g_bot[i].min_skill = 0.88f;
        g_bot[i].form_step = 0.005f;
        g_bot[i].crash = 0;
        g_bot[i].done_laps = 90.0f;
        g_bot[i].skill = 1.0f;
    }
    if (settings_value("Autocalibrate AI Mode", 0) != 0) {
        /* Autocalibrate AI Mode (spec_petits_systemes 2): sub_428B90 jumps to its end, before the RCD and before the
           PLR's scales; each car keeps a car's values without a talent block. */
        for (i = 0; i < g_count; i++) {
            g_bot[i].pace_now = g_bot[i].pace;
            g_bot[i].slump = 0;
            g_bot[i].form_next = 0;
        }
        g_slumps = 0;
        return;
    }
    if (!talent_folder(folder, sizeof(folder))) {
        finish_talent();
        return;
    }
    fd = plat_dir_open(folder);
    if (fd < 0) {
        finish_talent();
        return;
    }
    memset(&ent, 0, sizeof(ent));
    while (plat_dir_read(fd, &ent) > 0) {
        uint8_t *data = 0;
        size_t size = 0;
        const char *speed;
        float sp;
        size_t nlen;
        if (ent.st.is_dir) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        nlen = strlen(ent.name);
        if (nlen < 5 || strcasecmp(ent.name + nlen - 4, ".rcd") != 0) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        if (!find_ci(folder, ent.name, path, sizeof(path)) || !read_file(path, &data, &size) || !data) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        speed = strstr((char *)data, "Speed=");
        sp = speed ? (float)atof(speed + 6) : 100.0f;
        for (i = 0; i < g_count; i++) talent_file(&g_bot[i], (const char *)data, sp, &ai);
        free(data);
        memset(&ent, 0, sizeof(ent));
    }
    plat_dir_close(fd);
    finish_talent();
}

/* The vehicle of an AI car: 0 when it uses the player's physics files (a copy of the player's car), else a
   definition of its own (its HDV, engine, tyres, model wheels, default setup), with its tables, profile and
   fuel plan built once for every car that uses it. */
/* The test log's line 0: the AIW, the season plan, a vehicle that could not be read (ai_vehicle_line). */
static char g_note0[640];

/* The Classes of a .veh (the vehicle class the fixed setups are kept under). */
void ai_veh_classes(const char *veh, char *out, size_t cap) {
    uint8_t *data = 0;
    size_t size = 0;
    const char *p;
    out[0] = 0;
    if (!read_file(veh, &data, &size) || !data) return;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    for (p = (const char *)data; *p;) {
        const char *s = p, *e;
        while (*p && *p != '\n') p++;
        while (*s == ' ' || *s == '\t') s++;
        if (strncasecmp(s, "Classes", 7) == 0 && (s = strchr(s, '=')) && s < p) {
            s++;
            while (*s == ' ' || *s == '\t' || *s == '"') s++;
            for (e = s; e < p && *e != '"' && *e != '\r' && *e != '\n'; e++) {
            }
            snprintf(out, cap, "%.*s", (int)(e - s), s);
            break;
        }
        if (*p) p++;
    }
    free(data);
}

/* An AI car's setup file (sub_5BC880, sub_5B91C0, sub_5BBAD0 as landmarks), at each session's loading of the cars:
   - with Fixed Setups and Fixed AI Setups, the setup assigned to the track and the car's vehicle class (none: the HDV's);
   - else the track's SettingsFolder (the GDB's; without it, the track's name) + ".qual.svm" in practices 3 and 4 and
     the qualifying, + ".race.svm" in the other sessions, then + ".svm", looked for in the .veh's folder and each parent
     folder up to VehiclesDir (sub_476440, the walk of the .veh's own files);
   - else UserData/ + the GDB's SettingsAIQual (those three sessions), SettingsAI or SettingsCopy, the last one written
     winning in that order; the game takes that name without looking for it, and a missing file leaves the HDV's setup.
   out is the file when it is there, else "". why says which rule gave it. */
static void ai_setup_file(const char *veh, char *out, size_t cap, char *why, size_t wcap) {
    char folder[PATH_CAP], name[PATH_CAP], dir[PATH_CAP], key[PATH_CAP];
    int qual = g_race.kind >= 3 && g_race.kind <= 5, step;
    out[0] = 0;
    str_copy(why, wcap, "HDV");
    if (settings_value("Fixed Setups", 0) != 0 && settings_value("Fixed AI Setups", 0) != 0) {
        char cls[128];
        ai_veh_classes(veh, cls, sizeof(cls));
        if (garage_fixed_setup(cls, out, cap)) str_copy(why, wcap, "fixed");
        return;
    }
    if (!track_gdb_text("SettingsFolder", folder, sizeof(folder)) || !folder[0]) {
        const char *g = phys_track_gdb(), *s = strrchr(g, '/'), *b = strrchr(g, '\\'), *dot;
        if (b && (!s || b > s)) s = b;
        str_copy(folder, sizeof(folder), s ? s + 1 : g);
        dot = strrchr(folder, '.');
        if (dot) folder[dot - folder] = 0;
    }
    parent_of(veh, dir, sizeof(dir));
    for (step = 0; step < 2; step++) {
        snprintf(name, sizeof(name), "%s%s.svm", folder, step ? "" : qual ? ".qual" : ".race");
        if (veh_ref_find(dir, vref_vehicles_dir(), name, ".svm", out, cap)) {
            str_copy(why, wcap, step ? "veh .svm" : qual ? "veh .qual.svm" : "veh .race.svm");
            return;
        }
    }
    out[0] = 0;
    name[0] = 0;
    if (track_gdb_text("SettingsCopy", key, sizeof(key)) && key[0]) str_copy(name, sizeof(name), key);
    if (track_gdb_text("SettingsAI", key, sizeof(key)) && key[0]) str_copy(name, sizeof(name), key);
    if (qual && track_gdb_text("SettingsAIQual", key, sizeof(key)) && key[0]) str_copy(name, sizeof(name), key);
    if (!name[0]) return;
    snprintf(dir, sizeof(dir), "%s/UserData", plat_own_root(apps_root()));
    step = find_ci(dir, name, out, cap);
    snprintf(why, wcap, "UserData/%s%s", name, step ? "" : " (absent)");
    if (!step) out[0] = 0;
}

static int veh_for(const char *file, int body) {
    AiVeh *was = AV, *v;
    PerfT *was_pt = PT;
    int d;
    char setup[PATH_CAP], why[PATH_CAP];
    /* Its setup (sub_5B91C0): never the player's garage setup, so a car of the player's vehicle has its own definition
       too. Before 16 November 2026 such a car was a copy of the player's car, with the player's setup. */
    ai_setup_file(file, setup, sizeof(setup), why, sizeof(why));
    if (!phys_def_load_setup(file, setup, body, g_scratch)) {
        snprintf(g_note0, sizeof(g_note0), "vehicle not readable, player's car used: %s", file);
        return 0;
    }
    d = phys_state_def(g_scratch);
    if (d <= 0 || d >= AI_VEH_MAX) return 0;
    if (!g_veh[d]) {
        g_veh[d] = xmalloc(sizeof(AiVeh));
        memset(g_veh[d], 0, sizeof(AiVeh));
    }
    v = g_veh[d];
    if (!v->on) {
        /* Its parameters are read with its template loaded; the live car is put back after. The safety car is set up
           during the race (rolling start, caution), with the player's car live: before 12 November (afternoon) that car was
           left as the safety car's template, at the origin with no orientation, and fell through the track. */
        void *live = xmalloc((size_t)g_bytes);
        phys_state_save(live);
        veh_defaults(v);
        v->tmpl = xmalloc((size_t)g_bytes);
        memcpy(v->tmpl, g_scratch, (size_t)g_bytes);
        v->body = body;
        v->on = 1;
        av_set(v);
        phys_state_load(v->tmpl);
        load_params();
        /* With its collision feelers: read from its HDV or generated from its race model (spec_contact 3.1). */
        snprintf(v->note, sizeof(v->note), "vehicle %d %s: setup %s, top %.1f m/s, vmin %.1f, wb %.2f, len %.2f wid %.2f, %.0f kg, body %d; %s",
                 d, file, why, v->top, v->vmin, v->wb, v->len, v->wid, v->perf.m, body, phys_def_feelers_note(d));
        {
            /* Its compounds as the port reads them: the game's rain names, and the slicks of ~Slicks In The Wet
               (physics.c compound_slick); the log's only */
            size_t n = strlen(v->note);
            int c;
            for (c = 0; c < v->ncmp && n + 64 < sizeof(v->note); c++)
                n += (size_t)snprintf(v->note + n, sizeof(v->note) - n, "%s%d %s (%s)", c ? ", " : "; compounds: ", c, v->cmp[c].name,
                                      v->cmp[c].rain ? "rain" : (v->cmp[c].sw_s[0] | v->cmp[c].sw_s[2]) ? "slick" : "treaded");
        }
        AV = was;
        PT = was_pt;
        phys_state_load(live);
        free(live);
    }
    return d;
}

int ai_vehicle_line(int v, char *out, size_t cap) {
    const char *note = v == 0 ? g_note0 : v > 0 && v < AI_VEH_MAX && g_veh[v] ? g_veh[v]->note : "";
    if (!note[0] || !out || cap == 0) return 0;
    snprintf(out, cap, "ai %s", note);
    return 1;
}

/* ---------- The field of the weekend ----------
   Entries drawn this weekend: the opponents of the session's setup, then one per Add AI; an entry booted out of the
   session (Boot) does not come back at the next session. The car of entry d is the vehicle slot 1 + d (the player is
   slot 0, sub_480190's "slot"). */
static void park_home(Bot *b, const char *why);
static int g_wk_n = -1;
/* Per entry (g_wk_room of them, grown with the weekend's entries: no bound but the field's): booted out, the 0-based
   race grid slot from the qualifying (-1 none), and its pit and garage spot (-1 none: not searched yet, or no garage
   left; see garage_search). */
static unsigned char *g_wk_gone;
/* The weekend's entries driven on another machine (the multiplayer's remote cars, ai_set_remote): a field made again
   (ai_start: a new session, the start's placings) keeps them remote. */
static unsigned char *g_wk_remote;
static int *g_grid_of;
static int *g_wk_pit, *g_wk_spot;
static int g_wk_room;
static int g_grid_set;
static unsigned char g_grid_free[GAME_FIELD_MAX]; /* grid slots given this field to entries without a qualifying place */
/* The player's pit and garage spot for the weekend (ai_player_garage), -1 without. */
static int g_pl_pit = -1, g_pl_spot = -1, g_pl_grid, g_slots;

/* Room for n entries of the weekend: a new one is not booted, has no qualifying place and no garage yet. */
static void wk_room(int n) {
    int d;
    if (n <= g_wk_room) return;
    g_wk_gone = xrealloc(g_wk_gone, (size_t)n);
    g_wk_remote = xrealloc(g_wk_remote, (size_t)n);
    g_grid_of = xrealloc(g_grid_of, sizeof(int) * (size_t)n);
    g_wk_pit = xrealloc(g_wk_pit, sizeof(int) * (size_t)n);
    g_wk_spot = xrealloc(g_wk_spot, sizeof(int) * (size_t)n);
    for (d = g_wk_room; d < n; d++) {
        g_wk_gone[d] = 0;
        g_wk_remote[d] = 0;
        g_grid_of[d] = -1;
        g_wk_pit[d] = g_wk_spot[d] = -1;
    }
    g_wk_room = n;
}

static int wk_gone(int d) {
    return d >= 0 && d < g_wk_room && g_wk_gone[d];
}

void ai_weekend_begin(void) {
    int d;
    g_wk_n = -1;
    if (g_wk_room > 0) memset(g_wk_gone, 0, (size_t)g_wk_room);
    if (g_wk_room > 0) memset(g_wk_remote, 0, (size_t)g_wk_room);
    for (d = 0; d < g_wk_room; d++) g_wk_pit[d] = g_wk_spot[d] = -1;
    g_pl_pit = g_pl_spot = -1;
    g_grid_set = 0;
}

void ai_set_grid(const int *grid_of_slot, int n) {
    int d;
    wk_room(n - 1);
    for (d = 0; d < g_wk_room; d++) g_grid_of[d] = -1;
    g_grid_set = 0;
    if (!grid_of_slot || n <= 0) return;
    for (d = 0; 1 + d < n; d++) g_grid_of[d] = grid_of_slot[1 + d];
    g_grid_set = 1;
}

int ai_entries(void) {
    return g_wk_n > 0 ? g_wk_n : 0;
}

/* The VEH's PitGroup, else its Team (as the player's car, race.c). */
static void veh_group(const char *file, char *out, size_t cap) {
    static const char *const keys[2] = {"PitGroup", "Team"};
    uint8_t *text = 0;
    size_t size = 0;
    int k;
    out[0] = 0;
    if (!file || !file[0] || !read_file(file, &text, &size) || !text) return;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (k = 0; k < 2 && !out[0]; k++) {
        const char *p = (const char *)text;
        size_t kl = strlen(keys[k]);
        while (p && *p && !out[0]) {
            const char *e = strchr(p, '\n');
            char line[160], *c;
            size_t n = e ? (size_t)(e - p) : strlen(p);
            if (n >= sizeof(line)) n = sizeof(line) - 1;
            memcpy(line, p, n);
            line[n] = 0;
            p = e ? e + 1 : 0;
            c = strstr(line, "//");
            if (c) *c = 0;
            c = str_trim(line);
            if (strncasecmp(c, keys[k], kl) == 0) {
                char *v = str_trim(c + kl);
                if (*v != '=') continue;
                v = str_trim(v + 1);
                if (*v == '"') {
                    char *q = strchr(++v, '"');
                    if (q) *q = 0;
                }
                str_copy(out, cap, v);
            }
        }
    }
    free(text);
}

/* The pits of the game's table (spec_nombre_adversaires 3.3; sub_483220, sub_4835B0, sub_4835F0 as landmarks): pit t
   is the t-th group of the rFm's PitGroupOrder (the lines the game keeps, rfm.c), counted from the end with the
   track's ReversePitOrder. The index of that group in the file's order. */
static int pit_group_at(const Rfm *rfm, int t) {
    return track_reverse_pits() ? rfm->pit_group_count - 1 - t : t;
}

/* How many cars share pit t (sub_4835F0 as a landmark): its group's number; a pit past the groups takes the first
   pit's, 2 without any group. */
static int pit_share(int t) {
    const Rfm *rfm = rfm_current();
    if (!rfm || rfm->pit_group_count <= 0) return 2;
    if (t < 0 || t >= rfm->pit_group_count) t = 0;
    return rfm->pit_share[pit_group_at(rfm, t)];
}

/* The pit of a car (sub_480190 as a landmark; spec_placement 3.9, spec_modeles_voiture 6.4.4): in a race session when
   the rFm orders the pits by qualifying, its grid place (0..51); otherwise the first pit of the table whose group is
   the VEH's PitGroup, the vehicle slot modulo 15 when no group has that name. */
static int group_pit(const char *group, int slot, int race, int grid) {
    const Rfm *rfm = rfm_current();
    int t;
    if (race && rfm && rfm->pit_by_qualifying) {
        t = grid;
        if (t < 0) t = 0;
        if (t > 51) t = 51;
        return t;
    }
    if (rfm) {
        for (t = 0; t < rfm->pit_group_count && t < 52; t++) {
            if (strcasecmp(rfm->pit_groups[pit_group_at(rfm, t)], group) == 0) return t;
        }
    }
    return slot % 15;
}

/* Garage spot `spot` of pit `pit` held by another car of the session: the player (self -1) or an entry still in the
   weekend (self its index). A car without a pit holds nothing. */
static int garage_held(int pit, int spot, int self) {
    int d;
    if (self != -1 && g_pl_pit == pit && g_pl_spot == spot) return 1;
    for (d = 0; d < g_wk_room; d++) {
        if (d != self && !g_wk_gone[d] && g_wk_pit[d] == pit && g_wk_spot[d] == spot) return 1;
    }
    return 0;
}

static int garage_ok(int pit, int spot) {
    float pos[3], yaw;
    return track_garage(pit, spot, pos, &yaw);
}

/* The game's garage search (spec_nombre_adversaires 3.3; sub_480190 as a landmark), for a car whose own pit is `own`
   (self: -1 the player, else its entry). The spots of a pit are tried in the order 0, 2, 1, as many as cars share the
   pit (pit_share). First its own pit, when its stall and its garage 0 are defined: a spot of that count that is not
   defined opens the three (the game's "tried to assign invalid garage location"). Then every pit 0 to 51 with a
   defined stall, in three rounds: the spots of its count, then the next spot of the order, then the rest. A spot is
   free when it is defined and no other car of the session holds it. Nothing free: no pit, -1 / -1 (the car is then
   posed on garage 0 of pit 0 and stops at pit 0's stall). Returns 1 when a spot was found. */
static int garage_search(int own, int self, int *pit, int *spot) {
    static const int order[3] = {0, 2, 1};
    int n, k, round, t;
    *pit = *spot = -1;
    if (track_pit_valid(own) && garage_ok(own, 0)) {
        n = pit_share(own);
        if (n > 3) n = 3;
        for (k = 0; k < n; k++) {
            int s = order[k];
            if (!garage_ok(own, s)) {
                if (n < 3) n = 3;
            } else if (!garage_held(own, s, self)) {
                *pit = own;
                *spot = s;
                return 1;
            }
        }
    }
    for (round = 0; round < 3; round++) {
        for (t = 0; t < 52; t++) {
            int share = pit_share(t), next, lo, hi;
            if (share > 3) share = 3;
            if (share < 0) share = 0;
            next = share + 1 < 3 ? share + 1 : 3;
            lo = round == 0 ? 0 : round == 1 ? share : next;
            hi = round == 0 ? share : round == 1 ? next : 3;
            if (lo >= hi || !track_pit_valid(t)) continue;
            for (k = lo; k < hi; k++) {
                if (garage_ok(t, order[k]) && !garage_held(t, order[k], self)) {
                    *pit = t;
                    *spot = order[k];
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* The player's garage (sub_482E80 as a landmark): searched at the car's first placement of the weekend and kept for
   it (the game sets a car's pit to -1 only when it loads or unloads the vehicle, sub_480B90 / sub_481980); a car
   without one searches again at each placement. */
int ai_player_garage(const char *group, int race, int grid, int *pit, int *spot) {
    if (g_pl_pit < 0) garage_search(group_pit(group ? group : "", 0, race, grid), -1, &g_pl_pit, &g_pl_spot);
    *pit = g_pl_pit;
    *spot = g_pl_spot;
    return g_pl_pit >= 0;
}

/* ---- The multiplayer's garages (spec_multijoueur 8.10) ----
   The game searches a car's garage on each machine when the car loads there (sub_52FA50 -> sub_480B90 sets its pit to
   -1, sub_480D90 -> sub_482E80 -> sub_480190), seeing the cars loaded before it, and at a race's start in multiplayer
   every car again in the slots' order (sub_4647E0). The port's server keeps its own search (the cars it loads: its
   player, its AI, each joiner) and its clients take its result for every car (net.c), so that every machine has the
   same garages. */

static void occupy_pits(void);
static void stall_wp(Bot *b);

static int entry_of(int index) {
    int d;
    if (index < 0 || index >= g_count) return -1;
    d = g_bot[index].slot - 1;
    return d >= 0 && d < g_wk_room ? d : -1;
}

int ai_garage(int index, int *pit, int *spot) {
    int d;
    *pit = *spot = -1;
    if (index < 0) {
        *pit = g_pl_pit;
        *spot = g_pl_spot;
        return 1;
    }
    d = entry_of(index);
    if (d < 0) return 0;
    *pit = g_wk_pit[d];
    *spot = g_wk_spot[d];
    return 1;
}

/* A field car's pit and garage (bot_make's): its home, its stall and the stall's waypoint. */
static void bot_garage(Bot *b, int pit, int spot) {
    float pos[3], yaw = 0;
    int placed = pit >= 0 && spot >= 0 && track_garage(pit, spot, pos, &yaw);
    if (!placed && !track_garage(0, 0, pos, &yaw)) return;
    b->team = placed ? pit : -1;
    memcpy(b->home, pos, sizeof(b->home));
    b->home_yaw = yaw;
    if (!track_pit(b->team >= 0 ? b->team : 0, b->stall, &b->stall_yaw)) {
        memcpy(b->stall, pos, sizeof(b->stall));
        b->stall_yaw = yaw;
    }
    stall_wp(b);
}

void ai_set_garage(int index, int pit, int spot) {
    int d;
    if (pit < 0 || spot < 0 || pit > 51 || spot > 2) pit = spot = -1;
    if (index < 0) {
        g_pl_pit = pit;
        g_pl_spot = spot;
    } else {
        d = entry_of(index);
        if (d < 0) return;
        g_wk_pit[d] = pit;
        g_wk_spot[d] = spot;
        if (g_bot[index].car) bot_garage(&g_bot[index], pit, spot);
    }
    occupy_pits();
}

/* The race's search again in multiplayer (sub_4647E0 -> sub_480190 on each car of the slot table, after the grid's
   places): the player's car (slot 0) first, then the field's entries in their order, each seeing the others' garages
   as they stand (none cleared first), its own pit by its group, or by its grid place when the rFm orders the pits by
   qualifying. */
void ai_garages_again(const char *player_group, int player_grid) {
    int d;
    if (!g_no_player) garage_search(group_pit(player_group ? player_group : "", 0, 1, player_grid), -1, &g_pl_pit, &g_pl_spot);
    for (d = 0; d < g_wk_n && d < g_wk_room; d++) {
        char file[192], group[64];
        if (g_wk_gone[d]) continue;
        group[0] = 0;
        if (apps_ai_file(d, file, sizeof(file))) veh_group(file, group, sizeof(group));
        garage_search(group_pit(group, 1 + d, 1, g_grid_of[d]), d, &g_wk_pit[d], &g_wk_spot[d]);
    }
}

/* The pits with a car (the player's and every car of the field): doors, tents and boxes (track_occupy_pits). */
static void occupy_pits(void) {
    int teams[g_count + 1], nt = 0, i, k;
    if (g_pl_pit >= 0) teams[nt++] = g_pl_pit;
    for (i = 0; i < g_count; i++) {
        int seen = 0;
        if (g_bot[i].booted) continue;
        for (k = 0; k < nt; k++) if (teams[k] == g_bot[i].team) seen = 1;
        if (!seen) teams[nt++] = g_bot[i].team;
    }
    track_occupy_pits(teams, nt);
}

/* The car of entry d into the field (g_bot[g_count]): its pit and garage spot, its grid slot in the race (the qualifying's
   order once known, else the slots in order with the player's left out), its vehicle and look. *slot / *place are the
   cursors of the grid slots taken in order. 0 when it finds no place. */
/* The lane point a car stops at for its stall (b->stall): its branch and point. */
static void stall_wp(Bot *b) {
    b->branch = branch_near(b->stall[0], b->stall[2]);
    b->stop_wp = nearest_branch(b->stall[0], b->stall[2], b->branch);
    {
        /* A stall stub (a point at PitPos whose next is itself, hung on the lane, as in the ISI AIWs) is never on
           the car's route: the car stops at the lane point beside it, the stall then lies across the lane. With
           the stub itself the approach had no direction and needed the car within 0.5 m of PitPos, so the car
           drove past its stall and on round the lap in the pit state. */
        TrackPoint sp, rp;
        if (b->stop_wp >= 0 && wp_line(b->stop_wp, &sp) && (sp.next == b->stop_wp || sp.next < 0)) {
            int ref = sp.link >= 0 ? sp.link : sp.prev;
            if (ref >= 0 && wp_line(ref, &rp) && rp.branch != sp.branch)
                b->stop_wp = nearest_branch(b->stall[0], b->stall[2], rp.branch);
        }
    }
    {
        /* The game's stall waypoint (sub_430000, at each session): the stall stub of the car's pit, the one point of the
           branch GAME_SLOTS + pitlanes + pit (the stall branches follow the lanes' and the grid slots'; sub_41B2B0 ->
           sub_41B170, the nearest of that branch to PitPos), else the waypoint nearest PitPos (sub_41AEE0: the main
           loop and the lanes). Its link (wp_ptrs' third value) is the lane point the walk slows for (curvature 0.8):
           a stub's lane point beside the stall; none for a lane point. Brianza_JR's AIW has no stall stubs (its
           branches are the main loop and the lane), so every car's stall waypoint there is the lane point nearest its
           PitPos, without a link (approach_stall). A car without a pit takes pit 0's (the game's tables bound a
           negative index to 0). */
        int n = track_line_count(), br = GAME_SLOTS + track_pitlanes() + (b->team >= 0 ? b->team : 0), i;
        float best = 3.4e38f;
        TrackPoint p;
        b->stall_g = -1;
        for (i = 0; i < n; i++) {
            float dx, dy, dz, d;
            if (!wp_line(i, &p) || p.branch != br) continue;
            dx = p.x - b->stall[0];
            dy = p.y - b->stall[1];
            dz = p.z - b->stall[2];
            d = dx * dx + dy * dy + dz * dz;
            if (d < best) {
                best = d;
                b->stall_g = i;
            }
        }
        if (b->stall_g < 0) b->stall_g = track_nearest_wp(b->stall, -1, 0);
        b->stall_lk = b->stall_g >= 0 && wp_line(b->stall_g, &p) && p.link >= 0 && p.link < n ? p.link : -1;
        /* ~AI Turns Into Its Stall (port.h): a stall without a link is approached as a stub's (approach_stall). */
        b->stall_turn = b->stall_lk < 0 && b->stall_g >= 0 && port_on(PORT_AI_TURNS_INTO_STALL);
    }
}

static int bot_make(int d, int on_grid, int *slot, int *place, int at) {
    Bot *b = &g_bot[at];
    float pos[3], yaw = 0, hint, garage_yaw;
    float garage[3];
    char file[192];
    int team, spot = 0, placed, grid = -1;
    free(b->car);
    bot_wipe(b);
    file[0] = 0;
    if (!apps_ai_file(d, file, sizeof(file))) file[0] = 0;
    /* Its race grid place: the qualifying's order, else the slots in order, the player's left out (the pit box rule
       reads it, 6.4.4). */
    if (g_grid_set && d < g_wk_room && g_grid_of[d] >= 0) {
        grid = g_grid_of[d];
    } else if (g_grid_set) {
        /* An entry without a qualifying place (added since): the first slot nobody else has. */
        int s2, x, used;
        for (grid = -1, s2 = 0; s2 < GAME_FIELD_MAX && grid < 0; s2++) {
            used = s2 == g_pl_grid || g_grid_free[s2];
            for (x = 0; x < g_wk_room && !used; x++) used = g_grid_of[x] == s2 && !g_wk_gone[x];
            if (!used) grid = s2;
        }
        if (grid >= 0) g_grid_free[grid] = 1;
    } else {
        while (*place == g_pl_grid) (*place)++;
        grid = (*place)++;
    }
    b->gnum = grid >= 0 ? grid + 1 : 0;
    /* Its garage (spec_nombre_adversaires 3.3): kept from its first placement of the weekend; a car without one (none
       searched yet, or none left then) searches at this placement, seeing every other car of the session. */
    if (g_wk_pit[d] < 0) {
        char group[64];
        veh_group(file, group, sizeof(group));
        garage_search(group_pit(group, 1 + d, g_race.race, grid), d, &g_wk_pit[d], &g_wk_spot[d]);
    }
    team = g_wk_pit[d];
    spot = g_wk_spot[d];
    placed = team >= 0 && track_garage(team, spot, pos, &yaw);
    if (!placed) {
        /* No garage left in any pit (a field bigger than the track's garages): no pit (-1), posed on garage 0 of pit
           0, over the car that may be there, and stopping at pit 0's stall (the game's tables bound a negative
           index to 0, sub_41B8C0 / sub_41B840). No spot is held. */
        team = -1;
        placed = track_garage(0, 0, pos, &yaw);
    }
    b->team = team;
    garage[0] = pos[0];
    garage[1] = pos[1];
    garage[2] = pos[2];
    garage_yaw = yaw;
    if (!track_pit(team >= 0 ? team : 0, b->stall, &b->stall_yaw)) {
        b->stall[0] = pos[0];
        b->stall[1] = pos[1];
        b->stall[2] = pos[2];
        b->stall_yaw = yaw;
    }
    stall_wp(b);
    if (on_grid) {
        int s = grid;
        if (!g_grid_set) {
            while (*slot < g_slots && *slot == g_pl_grid) (*slot)++;
            s = *slot;
        }
        if (s >= 0 && s < g_slots && track_grid(s, pos, &yaw)) {
            if (!g_grid_set) (*slot)++;
            b->grid = s + 1;
            b->state = ST_GRID;
        } else if (!placed) {
            return 0;
        } else {
            b->state = ST_GARAGE;
        }
    } else if (!placed) {
        if (!track_pit(team >= 0 ? team : 0, pos, &yaw)) return 0;
        b->state = ST_GARAGE;
        garage[0] = pos[0];
        garage[1] = pos[1];
        garage[2] = pos[2];
        garage_yaw = yaw;
    } else {
        b->state = ST_GARAGE;
    }
    hint = pos[1];
    b->pos[0] = pos[0];
    b->pos[1] = pos[1];
    b->pos[2] = pos[2];
    b->yaw = yaw;
    yaw_rot(yaw, b->rot);
    b->body = 0;
    b->veh = 0;
    b->veh_file[0] = 0;
    if (file[0]) {
        str_copy(b->veh_file, sizeof(b->veh_file), file);
        /* A replayed car's own levels, its entry's code (sub_480A90), for its body and its physics. */
        b->up_has = (unsigned char)apps_ai_upgrade_code(d, b->up_code);
        phys_ai_code_begin(b->up_has ? b->up_code : 0);
        b->body = spin_load_body(file);
        b->veh = veh_for(file, b->body);
        phys_ai_code_end();
    }
    spin_use_body(b->body);
    snap(b, hint);
    if (b->pos[1] == hint) b->pos[1] = hint + spin_ground_lift();
    /* Home is the AIW garage position; every pose converts it the same way. */
    b->home[0] = garage[0];
    b->home[1] = garage[1];
    b->home[2] = garage[2];
    b->home_yaw = garage_yaw;
    b->front_z = spin_front_z(b->body);
    b->release = g_count * 0.8f;
    b->leaving = 0;
    b->wp = b->state == ST_GRID ? ahead_of(b, start_branch()) : -1;
    /* Its place along the lap from the start: on a slot before the line, s - L (spec_classement 1). */
    bot_line_init(b);
    b->lap_open = 0;
    b->wob_per = 2.0f + (float)(game_rand() % 8);
    b->wob_amp = 0.1f + 0.01f * (float)(game_rand() % 90);
    b->wob_rho = 0;
    b->thr_cap = 1.0f;
    if (!apps_ai_info(d, b->name, sizeof(b->name), b->team_name, sizeof(b->team_name), b->cls, sizeof(b->cls))) {
        b->name[0] = 0;
    }
    apps_ai_paint(d, b->veh_dir, sizeof(b->veh_dir), b->livery, sizeof(b->livery));
    /* Autocalibrate AI Mode: its <scene>.ini (sub_430000, in every session) and the learning step's reset (sub_4304B0:
       armed, nothing due). */
    lrn_read(b);
    b->lr_armed = 1;
    b->lr_due = 3.4028235e38f;
    plant(b);
    b->lap_fuel = b->fuel;
    b->place = grid;
    b->slot = 1 + d;
    if (d < g_wk_room && g_wk_remote[d]) {
        /* A remote car stays one (ai_set_remote). */
        b->remote = 1;
        b->rm_hidden = 1;
        b->rm_parts = 0x3FFFFu;
        b->rm_fade = 1.0f;
    }
    spin_use_body(0);
    if (at == g_count) g_count++;
    return 1;
}

static int g_sc_body; /* (defined with the safety car below) */

int ai_field_plan(int *cars) {
    int want = g_wk_n >= 0 ? g_wk_n : apps_ai_count(), most = ai_opponents_max(), d, n = 0, c = 0, i;
    char(*gens)[96] = xmalloc(sizeof(*gens) * (size_t)(most > 0 ? most : 1));
    for (d = 0; d < want && c < most; d++) {
        char file[192], gen[96];
        if (g_wk_n >= 0 && wk_gone(d)) continue;
        c++;
        if (!apps_ai_file(d, file, sizeof(file)) || !spin_veh_graphics(file, gen, sizeof(gen)) || !gen[0]) continue;
        for (i = 0; i < n && strcasecmp(gens[i], gen) != 0; i++) {
        }
        if (i == n) str_copy(gens[n++], sizeof(gens[0]), gen);
    }
    free(gens);
    if (cars) *cars = c;
    return n;
}

static void walk_ab_reset(void);

void ai_start(int player_grid, int on_grid) {
    walk_ab_reset();
    int want, slot = 0, place = 0, d;
    /* The safety car's model, loaded at the first tick of a race, stays for the weekend like the field's. */
    int sc_model = g_sc_body;
    ai_reset();
    phys_defs_clear();
    g_note0[0] = 0;
    phys_set_rivals(0, 0);
    /* The models of the cars: those of the last field are kept, the field takes them again (spin_load_body finds them
       loaded); the ones it leaves are freed once it is planted. */
    spin_bodies_begin();
    spin_field_room(ai_opponents_max() + 1);
    memset(g_grid_free, 0, sizeof(g_grid_free));
    /* The session's tables for its capacity (the cars of the last field were freed by ai_reset). */
    bots_room(ai_opponents_max());
    g_bytes = phys_state_bytes();
    if (!g_hold) g_hold = xmalloc((size_t)g_bytes);
    if (!g_scratch) g_scratch = xmalloc((size_t)g_bytes);
    phys_state_save(g_hold);
    /* The track's AI tyre wear and grip (GDB), before any AI car mounts its tyres. */
    phys_set_ai_track_mults(track_gdb_value("AITireWear", 1.0f), track_gdb_value("AIDryGrip", 1.0f), track_gdb_value("AIWetGrip", 1.0f));
    g_count = 0;
    g_run = 0;
    /* The AIW's line keys first: every line latitude below reads them; then where the timing lines cut the lap. */
    aiw_lines();
    lines_find();
    snprintf(g_note0, sizeof(g_note0), "aiw: %s, %d points, lap %.1f m (track.c %.1f), lines %d, line at %.1f, sector 1 %.1f, sector 2 %.1f, "
             "SafetyCarReleaseDist %.2f %.2f, ultracarefulyellow %d, AIDraftStickiness %.2f",
             g_aw_ok ? "keys read" : "keys not read", g_aw_n, g_aw_L, track_lap_length(), track_lines_n(), g_tline_s[0], g_tline_s[1], g_tline_s[2],
             g_sc_rel[0], g_sc_rel[1], g_ucy, g_draft_stick);
    /* The line with the session's wetness (spec_meteo 6.2), before its geometry and every speed profile. */
    wet_line_start();
    geo_build(track_line_count());
    /* The AIW's learned offsets (Autocalibrate AI Mode): zero at a new AIW, kept otherwise. */
    lrn_room();
    /* Vehicle 0: the player's; its AI cars are copies of the player's car. Then Brake Help's profile, from the
       player's car (race.c builds it again when the player drives). */
    veh_defaults(&g_veh0);
    g_veh0.on = 1;
    g_veh0.tmpl = g_hold;
    av_set(&g_veh0);
    /* The builds of the session's load move the lines (spec_ai_physics 15): with no lap estimate yet (the first session
       on this AIW), the player's car in reference mode first (sub_461680 -> sub_480D90 -> sub_59D750 as landmarks);
       then each vehicle in race mode, the player's first (sub_428730), and each opponent's vehicle as it is loaded. */
    g_build_lines = 1;
    if (!g_lap_known) bh_build(1);
    load_params();
    /* Port: Brake Help's profile and the steward's reference times from the player's car in reference mode from the
       start (the game keeps the last vehicle's race profile until the player gets in), the lines left. */
    bh_build(0);
    /* The weekend's field: the opponents at its first session, the same entries afterwards (Add AI, Boot). */
    if (g_wk_n < 0) g_wk_n = apps_ai_count();
    wk_room(g_wk_n);
    want = g_wk_n;
    g_slots = track_grid_count();
    if (player_grid < 0 || player_grid >= g_slots) player_grid = 0;
    /* Without the local player's car (the kiosk, sub_472580): no slot is kept for it, the field takes the grid from
       the first. */
    g_pl_grid = g_no_player ? -1 : player_grid;
    if (g_no_player) g_pl_pit = g_pl_spot = -1;
    /* The vehicles are prepared in their list's order, the player's first (sub_461680 -> sub_480D90 -> sub_5A1630 as
       landmarks): every vehicle's 40 Hz object draws its launch speed and clutch rate there, the player's too (the
       shared table's next u, then its next nu), before the field's (plant). Until 23 November 2026 the port drew
       nothing for the player's vehicle. */
    if (!g_no_player) {
        float lu = particles_u(), lnu = particles_nu();
        phys_player_launch(lu, lnu);
    }
    for (d = 0; d < want && g_count < g_cap; d++) {
        if (g_wk_gone[d]) continue;
        /* The game's loading screen during a race load: a picture after each car (loadbar.h; nothing otherwise). */
        if (bot_make(d, on_grid, &slot, &place, g_count)) loadbar_vehicle();
    }
    /* Entries past a full field are not drawn: the next Add AI takes the one after the last car. */
    if (d < g_wk_n) g_wk_n = d;
    g_build_lines = 0;
    av_set(&g_veh0);
    apply_talent();
    season_plan_read();
    {
        /* The test log names the season plan found in the event's GDB. */
        int k, j, hits = 0;
        size_t l = strlen(g_note0);
        for (k = 0; k < g_count; k++) {
            for (j = 0; j < g_strat_n; j++) {
                if (strcasecmp(g_strat[j].name, g_bot[k].name) == 0) hits++;
            }
        }
        if (l < sizeof(g_note0))
            snprintf(g_note0 + l, sizeof(g_note0) - l, "; season plan: PitWindow %d, %d strategies, %d for this field", g_pit_window,
                     g_strat_n, hits);
        /* The line adjustment of the load's builds (spec_ai_physics 15): builds, points moved, time (the load's cost). */
        l = strlen(g_note0);
        if (l < sizeof(g_note0))
            snprintf(g_note0 + l, sizeof(g_note0) - l, "; lines: %u builds, %u points moved, %.1f ms", g_ls_builds, g_ls_moved,
                     (double)g_ls_us / 1000.0);
        g_ls_builds = g_ls_moved = 0;
        g_ls_us = 0;
    }
    marks_reset();
    build_free();
    phys_state_load(g_hold);
    occupy_pits();
    spin_body_keep(sc_model);
    spin_bodies_end();
    /* The cars in the game's search grid (sub_480B90 as a landmark), in the order their vehicles are loaded: the
       player's, the field's, the safety car (spec_collisions_joueur 25). */
    objects_cars_clear();
    if (!g_no_player) objects_car_enter(AI_GRID_PLAYER);
    for (d = 0; d < g_count; d++) objects_car_enter(AI_GRID_FIELD + d);
    objects_car_enter(AI_GRID_SC);
}

/* Add AI (sub_4D8E70 / sub_4D9110 as landmarks, spec_menus_seance_options 2.6): the next opponent of the filter's draw
   joins the session in its pit's garage. The player's car stays the live one. Returns its index, -1 when the field is
   full or no place is found. */
static float g_stamp[GAME_OPPONENTS_MAX]; /* (defined with cross below) */

int ai_add(void) {
    char file[192];
    void *keep;
    int slot = 0, place, made, at = g_count, i;
    /* A full array takes the place of a car booted out (the field counts the cars present, as the game's). */
    for (i = 0; at >= g_cap && i < g_count; i++) {
        if (g_bot[i].booted) at = i;
    }
    if (at >= g_cap || g_wk_n < 0 || !g_bytes || !apps_ai_file(g_wk_n, file, sizeof(file))) return -1;
    wk_room(g_wk_n + 1);
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    place = g_slots;
    if (at < g_count) {
        /* The other cars forget what they knew of the car that was there. */
        for (i = 0; i < g_count; i++) memset(&g_bot[i].opp[at], 0, sizeof(g_bot[i].opp[at]));
        g_stamp[at] = 0;
    }
    made = bot_make(g_wk_n, 0, &slot, &place, at);
    if (made) {
        objects_car_leave(AI_GRID_FIELD + at);
        objects_car_enter(AI_GRID_FIELD + at);
        g_wk_n++;
        /* Its talent: the blocks are read again for the field (outside a race, where Add AI is offered, every car runs
           at its target pace). */
        av_set(&g_veh0);
        apply_talent();
        g_bot[at].garage_until = g_clock;
    }
    av_set(&g_veh0);
    phys_state_load(keep);
    free(keep);
    occupy_pits();
    return made ? at : -1;
}

int ai_present_count(void) {
    int i, n = 0;
    for (i = 0; i < g_count; i++) n += !g_bot[i].booted;
    return n;
}

/* Boot (sub_4D8BF0 / sub_4D8DB0): the car leaves the session. It is put back in its garage, out of the order, of the
   drawing and of every contact, and its entry does not come back at the next session. */
void ai_boot(int index) {
    void *keep;
    Bot *b;
    if (index < 0 || index >= g_count || !g_bytes) return;
    b = &g_bot[index];
    if (b->booted) return;
    b->booted = 1;
    /* Out of the running order: the ring is made again (sub_481980 resets it, sub_420F90). */
    g_ro_head = -1;
    b->retired = 2;
    b->done = 1;
    b->grid = 0;
    b->want_pit = b->to_box = 0;
    /* Its vehicle unloaded, it leaves the search grid (sub_481980). */
    objects_car_leave(AI_GRID_FIELD + index);
    if (b->slot >= 1 && b->slot <= g_wk_room) {
        /* The vehicle is unloaded (sub_481980 as a landmark): its pit and garage go back to -1, the spot is free. */
        g_wk_gone[b->slot - 1] = 1;
        g_wk_pit[b->slot - 1] = g_wk_spot[b->slot - 1] = -1;
    }
    if (b->car) {
        keep = xmalloc((size_t)g_bytes);
        phys_state_save(keep);
        phys_state_load(b->car);
        park_home(b, "boot");
        phys_state_save(b->car);
        phys_state_load(keep);
        free(keep);
    } else {
        b->state = ST_GARAGE;
    }
    occupy_pits();
}

int ai_present(int index) {
    return index >= 0 && index < g_count && !g_bot[index].booted;
}

int ai_slot(int index) {
    return index >= 0 && index < g_count ? g_bot[index].slot : -1;
}

/* The driver's name of AI car index (-2 the safety car), "" none. */
static Bot *sc_bot(void);
const char *ai_bot_name(int index) {
    if (index == -2) return sc_bot()->name;
    return index >= 0 && index < g_count ? g_bot[index].name : "";
}

static float g_stamp[GAME_OPPONENTS_MAX];

/* Outside a race a car is finished (status 1) at a crossing that reaches the lap limit or comes at the end's time or
   later (sub_46A350, spec_seances 3.3): kept for its results' FinishStatus. The time is the crossing's (sub_46A5C0
   compares the session's end with the crossing's time it is given, the event's on a remote car), not the tick's: a
   remote car's crossing is scored when it arrives, and its machine and every other one must judge it alike (until
   1 December 2026 the tick's clock, which a crossing received late had passed). */
static void session_done_test(Bot *b, double crossing) {
    if (g_race.race || b->sess_done || g_race.kind == 0) return;
    if ((g_race.laps > 0 && b->laps >= g_race.laps) || (g_race.t_end > 0 && (float)crossing >= g_race.t_end)) b->sess_done = 1;
}

/* The car's scoring status (the vehicle's +0x3D24): 2 retired, 3 disqualified, 1 finished (the flag in a race, the lap
   limit or a crossing after the end outside one), else 0. */
static int bot_status(const Bot *b) {
    return b->retired == 2 ? 2 : b->dq ? 3 : (b->finished || b->sess_done) ? 1 : 0;
}

int ai_session_done(int index) {
    return index >= 0 && index < g_count && g_bot[index].sess_done;
}

static void cross(Bot *b) {
    AiVeh *const AV = veh_sel(b);
    int index = (int)(b - g_bot);
    int bits;
    double tc;
    if (index < 0 || index >= g_count || !b->prev_valid) return;
    /* The lines its collision pass met (spec_collisions_joueur 26): each line is cut by the passes from the one its nose
       reaches it to the one its tail leaves it; the scoring takes the first (sub_46C6F0 keeps only a timing point in
       order), the controller's event comes at each (below). */
    bits = b->trig_met;
    /* Every crossing of the line arms the decision 2 s later, whatever its scoring makes of it: the game's trigger sends
       its event 1 to the controller after the scoring (sub_482790 -> sub_46C6F0, then sub_4292C0(1): +4029 = clock + 2),
       the lap out of the garage and a race's first crossing from a slot behind the line too. Until 18 November 2026 the
       port armed it at a timed lap only: a car out of its garage just before a practice's end did one more lap after
       the flag. */
    if (b->trig & TRIGGER_FINISH) b->line_check = g_clock + 2.0f;
    /* A finished or disqualified car's crossings are not scored any more, outside a qualifying (sub_469EA0's car test,
       spec_seances 3.3): no lap, split or results line on its way to the pits. */
    if (g_race.race ? b->finished != 0 : b->sess_done && !g_race.qualifying) return;
    if (bits & TRIGGER_SECTOR1) b->s1 |= 1;
    /* Split times for the HUD's BEST SPLIT (spec_hud 7.1); nothing reads them in the driving. */
    /* The time into the lap at a line (sub_46C6F0): the crossing's double less the lap's start, a float, at 53 bits; the
       lap's start the crossing's float. The crossing is the tick's clock less the part of the tick before the line
       (sub_595580, b->cross_t). Until 27 November 2026 the AI's float copy of the clock less the start, then the tick's
       double: every lap a whole number of ticks. */
    if (b->lap_open && (bits & TRIGGER_SECTOR1)) b->cur_split[0] = b->cross_t[1] - g_stamp[index];
    if (b->lap_open && (bits & TRIGGER_SECTOR2)) b->cur_split[1] = b->cross_t[2] - g_stamp[index];
    /* The results' stream (spec_menus_seance_options 3.1): every timing point of the car, the stream's line at the
       clock, its et the crossing's. */
    if (bits & TRIGGER_SECTOR1) results_cross(b->slot, 1, g_clock_s, b->cross_t[1], 0, 0, 0);
    if (bits & TRIGGER_SECTOR2) results_cross(b->slot, 2, g_clock_s, b->cross_t[2], 0, 0, 0);
    if (!(bits & TRIGGER_FINISH)) return;
    tc = b->cross_t[0];
    /* In a race the line only scores a lap once the car has been past the sector 1 line since the green (or past
       the line already), as the game's lap scoring does (sub_46A5C0 as a landmark): a car starting from a grid
       slot before the line opens its first lap there instead of scoring it. Before, a slot more than 5 s from the
       line scored a lap at once (half the grid of Brianza_JR was a lap up). */
    if (g_race.race && !b->s1) {
        b->s1 = 2;
        b->lap_open = 1;
        g_stamp[index] = (float)tc;
        b->lap_fuel = b->fuel;
        return;
    }
    b->s1 |= 2;
    if (!b->lap_open) {
        b->lap_open = 1;
        g_stamp[index] = (float)tc;
        b->lap_fuel = b->fuel;
        /* The lap out of the garage ends here, untimed; outside a race it is a lap of the car's count, as every crossing
           of the line (spec_seances 3.3). */
        if (b->remote) results_lap_pad(b->slot, b->laps);
        results_cross(b->slot, 0, g_clock_s, tc, -1.0f, AV->cap > 0 ? b->fuel / AV->cap : 0, g_place[index]);
        if (!g_race.race) {
            b->laps++;
            session_done_test(b, tc);
        }
        return;
    }
    {
        float t = tc - g_stamp[index];
        g_stamp[index] = (float)tc;
        /* A remote car whose laps before this machine's join came in its record: its results' lap numbers as its own
           machine's. */
        if (b->remote) results_lap_pad(b->slot, b->laps);
        results_cross(b->slot, 0, g_clock_s, tc, t > 5.0f ? t : -1.0f, AV->cap > 0 ? b->fuel / AV->cap : 0, g_place[index]);
        if (!(t > 5.0f)) return;
        if (!(b->best > 0) || t < b->best) {
            b->prev_best = b->best > 0 ? b->best : 0;
            b->best = t;
            b->best_split[0] = b->cur_split[0];
            b->best_split[1] = b->cur_split[1];
        }
        b->cur_split[0] = b->cur_split[1] = 0;
        b->last_lap = t;
        b->laps++;
        session_done_test(b, tc);
        if (b->lap_fuel >= b->fuel) b->last_burn = b->lap_fuel - b->fuel;
        b->lap_fuel = b->fuel;
        if (!(AV->k > 0) && b->last_burn > 0.3f && b->fuel < b->last_burn && b->state == ST_TRACK) b->want_pit = 1;
        /* The flag (sub_46A5C0, spec_seances 4.3): once anyone has it (phase 8), at the car's crossing; after a timed
           race's end, the car no other car (the player included) equals in laps, else at its TimedRaceNonLeaderLaps-th
           crossing after the end; else at the race's laps. The car asks for the pits 2 s later. */
        /* (A remote car's flag is its machine's: its status comes after its crossing, ai_remote_status.) */
        if (g_race.race && !b->finished && !b->remote) {
            int flag = g_race.checkered || g_ai_flag;
            /* The timed race's end against the crossing's float (sub_46A5C0). */
            if (!flag && g_race.end_clock > 0 && (float)tc >= g_race.end_clock) {
                int i, lead = g_race.player_laps < b->laps;
                for (i = 0; i < g_count && lead; i++)
                    if (i != index && g_bot[i].car && g_bot[i].laps >= b->laps) lead = 0;
                if (lead || ++b->after_end >= g_race.non_leader_laps) flag = 1;
            }
            if (!flag && g_race.laps > 0 && b->laps >= g_race.laps) flag = 1;
            if (flag) {
                b->finished = 1;
                /* The car's request for the pits 2 s later, the clock's double + 2 (flt_73400C); its finish time the
                   crossing's float less the green's (sub_46A5C0). */
                b->finish_at = (float)(g_clock_s + 2.0);
                b->finish_t = g_race.t_start >= 0 ? (float)tc - g_race.t_start : 0;
                g_ai_flag = 1;
            }
        }
    }
}

/* A uniform u where the game reads its shared table: rand / 32767, as the table holds them (gamerand.h). Before the
   game's generator, (rand() % 10000) / 10000 with newlib's 31 bits; with 15 bits that would favour u < 0.2768. */
static float unit_rand(void) {
    return game_rand_u();
}

/* Laps of fuel as the estimate counts them, truncated after taking 0.2 (spec_stands 3.1); 100 when fuel is not
   used. Without an estimate (k = 0) that is 0 laps, as in the game. */
static int fuel_laps(float litres) {
    if (!(g_mf > 0)) return 100;
    return (int)(litres * AV->k - 0.2f);
}

static int session_laps(void) {
    return g_race.laps > 0 ? g_race.laps : 1000000;
}

/* Season plan (spec_stands 3.2, 3.4 f): the game loads the track's GDB as the event of the season and reads
   PitWindow (laps between stops) and PitStopStrategies (one line per driver: "N - lap,lap...") from its block. The
   installed content only has strategies for the stock cars at Orchard Lake. */

/* Test words "pitstrat=Name_Of_Driver=2_-_4,8" and "pitwindow=N" (autotest.txt; '_' for a space): a strategy line and
   a PitWindow added to the event's, the effect of the season plan seen on any track (no installed event names an
   installed driver). */
static char g_test_strat[256];
static int g_test_window;

void ai_test_season_plan(const char *strat, int window) {
    char *p;
    str_copy(g_test_strat, sizeof(g_test_strat), strat ? strat : "");
    for (p = g_test_strat; *p; p++)
        if (*p == '_') *p = ' ';
    g_test_window = window;
}
static void season_plan_read(void) {
    uint8_t *text = 0;
    size_t size = 0;
    const char *p;
    int depth = 0, in_strat = 0, strat_depth = 0;
    g_pit_window = 0;
    g_strat_n = 0;
    if (!g_gdb_path[0] || !read_file(g_gdb_path, &text, &size) || !text) return;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    p = (const char *)text;
    while (*p) {
        char line[256], *c, *eq;
        size_t n = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (n + 1 < sizeof(line)) line[n++] = *p;
            p++;
        }
        while (*p == '\n' || *p == '\r') p++;
        line[n] = 0;
        c = strstr(line, "//");
        if (c) *c = 0;
        str_trim(line);
        if (!line[0]) continue;
        if (line[0] == '{') {
            depth++;
            continue;
        }
        if (line[0] == '}') {
            depth--;
            if (in_strat && depth < strat_depth) in_strat = 0;
            continue;
        }
        eq = strchr(line, '=');
        if (!eq) {
            if (depth == 1 && strcasecmp(line, "PitStopStrategies") == 0) {
                in_strat = 1;
                strat_depth = 2;
            }
            continue;
        }
        *eq = 0;
        str_trim(line);
        {
            char *val = str_trim(eq + 1);
            if (in_strat && depth == strat_depth) {
                if (g_strat_n >= g_strat_room) {
                    g_strat_room = g_strat_room ? 2 * g_strat_room : 32;
                    g_strat = xrealloc(g_strat, sizeof(Strat) * (size_t)g_strat_room);
                }
                str_copy(g_strat[g_strat_n].name, sizeof(g_strat[0].name), line);
                str_copy(g_strat[g_strat_n].val, sizeof(g_strat[0].val), val);
                g_strat_n++;
            } else if (depth == 1 && strcasecmp(line, "PitWindow") == 0) {
                g_pit_window = atoi(val);
            }
        }
    }
    free(text);
    if (g_test_strat[0] && strchr(g_test_strat, '=')) {
        char *eq = strchr(g_test_strat, '=');
        if (g_strat_n >= g_strat_room) {
            g_strat_room = g_strat_room ? 2 * g_strat_room : 32;
            g_strat = xrealloc(g_strat, sizeof(Strat) * (size_t)g_strat_room);
        }
        *eq = 0;
        str_copy(g_strat[g_strat_n].name, sizeof(g_strat[0].name), g_test_strat);
        str_copy(g_strat[g_strat_n].val, sizeof(g_strat[0].val), eq + 1);
        *eq = '=';
        g_strat_n++;
    }
    if (g_test_window > 0) g_pit_window = g_test_window;
}

void ai_set_track_files(const char *gdb_path) {
    str_copy(g_gdb_path, sizeof(g_gdb_path), gdb_path ? gdb_path : "");
}

/* A race plan from the driver's strategy: the first character gives the stops (1, 2, 3, else 4), the next two are
   skipped, then the laps; each lap / the fuel multiplier, truncated; the first stop past 5 laps from the end cuts the
   plan there. 0 without a strategy for this driver. */
static int season_strategy(Bot *b, int L) {
    const char *s = 0, *q;
    int k, n, i;
    for (k = 0; k < g_strat_n; k++) {
        if (strcasecmp(g_strat[k].name, b->name) == 0) s = g_strat[k].val;
    }
    if (!s || !s[0]) return 0;
    n = s[0] == '1' ? 1 : s[0] == '2' ? 2 : s[0] == '3' ? 3 : 4;
    q = s;
    for (k = 0; k < 3 && *q; k++) q++;
    for (i = 0; i < 6; i++) b->plan_lap[i] = L;
    for (i = 0; i < n && i < 5; i++) {
        int lap;
        while (*q && (*q < '0' || *q > '9')) q++;
        if (!*q) break;
        lap = atoi(q);
        while (*q >= '0' && *q <= '9') q++;
        b->plan_lap[i] = g_mf > 0 ? (int)((float)lap / g_mf) : L;
    }
    b->plan_n = n;
    for (i = 0; i < n && i < 5; i++) {
        if (b->plan_lap[i] > L - 5) {
            b->plan_n = i;
            for (k = i; k < 6; k++) b->plan_lap[k] = L;
            break;
        }
    }
    for (i = 0; i < 6; i++) b->plan_end[i] = 0;
    return 1;
}

/* Session plan, at the first update of a session. Race: one relay to the end, stops come from the
   fuel rule. Practice 1, 2, warmup, test: 3 or 4 outings of 3..7 laps. Practice 3, 4: outings ending
   at laps 11, 23, 35, 47 (3 outings once in 25). Qualifying: one stop after lap 3. Every planned stop
   of a non-race session ends an outing. Start fuel (first stop + 2) laps, capped by the tank; a full
   tank with Rules=1 outside the test day. */
static void plan_session(Bot *b) {
    AiVeh *const AV = veh_sel(b);
    int i, L = session_laps(), kind = g_race.kind;
    float e0;
    for (i = 0; i < 6; i++) {
        b->plan_lap[i] = L;
        b->plan_end[i] = 0;
    }
    b->plan_n = 0;
    b->relay = 0;
    b->n0 = 0;
    b->done = 0;
    b->s1 = 0;
    /* PitWindow + a draw of -1, 0 or 1, kept only with both the fuel and the tyre multipliers at 1. */
    b->window = 0;
    if (g_pit_window > 0 && g_mf == 1.0f && settings_value("Tire Wear Multiplier", 1.0f) == 1.0f)
        b->window = g_pit_window + game_rand() % 3 - 1;
    if (g_race.race) {
        /* One relay to the end unless the season gives this driver a strategy; none with neither fuel nor wear. */
        b->plan_n = 0;
        season_strategy(b, L);
        if (!(g_mf > 0) && settings_value("Tire Wear Multiplier", 1.0f) <= 0) {
            b->plan_n = 0;
            for (i = 0; i < 6; i++) b->plan_lap[i] = L;
        }
    } else if (kind == 5) {
        b->plan_n = 1;
        b->plan_lap[0] = 3;
        b->plan_end[0] = 1;
    } else if (kind == 3 || kind == 4) {
        b->plan_n = game_rand() % 25 == 0 ? 3 : 4;
        for (i = 0; i < b->plan_n; i++) {
            b->plan_lap[i] = 11 + 12 * i;
            b->plan_end[i] = 1;
        }
    } else if (kind == 0 && settings_value("Autocalibrate AI Mode", 0) != 0) {
        /* A test day with Autocalibrate AI Mode (sub_42B940 case 0): no planned stop, the first at lap 999 999 (spec_stands
           2.4), without the draws. */
        b->plan_n = 0;
        b->plan_lap[0] = 999999;
    } else {
        int run = 0;
        b->plan_n = 3 + (game_rand() & 1);
        for (i = 0; i < b->plan_n; i++) {
            run += 3 + game_rand() % 5;
            b->plan_lap[i] = run;
            b->plan_end[i] = 1;
        }
    }
    if (b->plan_lap[0] < 1) b->plan_lap[0] = 1;
    e0 = (float)(b->plan_lap[0] + 2) * AV->q;
    if (!(g_mf > 0)) e0 = 1.0f;
    if (e0 > AV->cap) e0 = AV->cap;
    if (AV->rules == 1 && kind != 0) e0 = AV->cap;
    b->fuel_target = e0;
    b->need_fuel = 1;
    b->plan_ready = 1;
    b->garage_until = 0;
    b->garage_test = 0;
    /* The AI made for the session sets the last phase the car saw to 0 (sub_430000): its first tick in the phase 5 is a
       change of phase, which takes it out of its wait (state 0) to its garage's way out (13, no delay; sub_430FC0). */
    b->green_go = 0;
    /* Its tyres for the session (spec_meteo 6.1): rain tyres at w_on 0.25 or more, here only, never in the pits. */
    if (b->car) {
        phys_state_load(b->car);
        b->compound = phys_ai_session_tyres(weather_wet_on());
        b->wx_back = -1;
        b->wx_asked = 0;
        b->wline = -1.0f;
        phys_ai_tyres(b->tread, b->wg, b->warm, b->wpit);
        phys_state_save(b->car);
    }
}

/* The cars of a pit (spec_stands 0, its "pit team-mates", 3.4 a and b): the game walks its whole list of cars
   (dword_756A78 for Value, sub_4314E0), the player's car among them whoever drives it, and takes every other car whose
   pit index (+0x5D3C) is the deciding car's; a car without a pit (-1) shares "pit -1" with every other such car
   (spec_nombre_adversaires 3.3). For each: its stop's state as its pit object keeps it (+0x279C: 0 none, 1 asked, 2 in
   the lane for its stall, 3 served, 4 done, until it leaves the lane; the port's ST_STOP is 3 until the car leaves its
   stall), its fuel and its own laps per litre (sub_42BFC0 reads the car's own estimate). For the port's choice ~Shared
   Stall Waits A Lap besides: whether its body stands over the stall's mark, where a car of the pit stops (its place,
   the 40 Hz object's position the game's readers take, within its own length of the mark; the game's own test of a car
   "at its stall", sub_424630, within sqrt 3 m, only hides such a car from the others), whether it is on its way out of
   the stall (the game's states 10 and 19), and its place's square distance to the mark. */
typedef struct StallMate {
    int who;       /* an AI index, PL_ID the player's car */
    int stop;      /* its stop's state, 0 to 4 */
    int at_stall;  /* its place within its length of the stall's mark */
    int leaving;   /* on its way out of the stall */
    float fuel, k; /* litres, laps per litre */
    float d2;      /* its place's square distance to the stall's mark */
} StallMate;

static int pl_place(float out[3]);

/* The stop's state of a car of the AI (its pit object's +0x279C as the port's lane states keep it): asked until its
   XPITIN line (lane_entry), then in the lane for its stall, served (and waiting at its stall: ST_STOP), done while it
   drives out of the lane. */
static int bot_stop_state(const Bot *o) {
    if (o->state == ST_STOP) return 3;
    if (o->state == ST_PIT && o->outbound && o->lane_entry) return 4;
    if (o->want_pit || o->to_box) return o->lane_entry ? 2 : 1;
    return 0;
}

/* Car j (-1 the player's car, else the field's car j) as a car of b's pit: 0 when it is not one. */
static int stall_mate(const Bot *b, int j, StallMate *m) {
    const Bot *o = 0;
    float at[3];
    int k, placed;
    memset(m, 0, sizeof(*m));
    if (j < 0) {
        if (g_no_player || b == &g_bot[PL_ID] || g_pl_pit != b->team) return 0;
        m->who = PL_ID;
        if (g_pl_ai && g_bot[PL_ID].car) {
            o = &g_bot[PL_ID];
        } else {
            /* The human player's car: its stop's state and fuel as race.c gives them (AiRace), its laps per litre the
               player's car's (the HUD's estimate), its place while he drives. */
            m->stop = g_race.player_stop;
            m->fuel = g_race.player_fuel;
            m->k = g_veh0.k;
            placed = pl_place(at);
            for (k = 0; k < 3; k++) at[k] -= b->stall[k];
            m->d2 = placed ? at[0] * at[0] + at[1] * at[1] + at[2] * at[2] : 1.0e12f;
            m->at_stall = m->d2 < g_veh0.len * g_veh0.len;
            return 1;
        }
    } else {
        o = &g_bot[j];
        if (o == b || o->booted || o->team != b->team) return 0;
        m->who = j;
    }
    m->stop = bot_stop_state(o);
    m->fuel = o->fuel;
    m->k = veh_of(o)->k;
    for (k = 0; k < 3; k++) at[k] = (o->car ? o->cgw[k] : o->pos[k]) - b->stall[k];
    m->d2 = at[0] * at[0] + at[1] * at[1] + at[2] * at[2];
    m->at_stall = m->d2 < veh_of(o)->len * veh_of(o)->len;
    m->leaving = o->state == ST_PIT && o->outbound && (o->exit_phase == 10 || o->exit_phase == 19);
    return 1;
}

/* Its laps of fuel as the game counts them (sub_42BFC0): trunc(F k - 0.2), 100 without fuel use. */
static int mate_fuel_laps(const StallMate *m) {
    if (!(g_mf > 0)) return 100;
    return (int)(m->fuel * m->k - 0.2f);
}

/* The journal's lines of the shared stall ("stall:"), with the others of the AI's journal. */
static void stall_note(const Bot *b, const char *what) {
    char line[320];
    size_t n;
    int who = (int)(b - g_bot);
    if (who == PL_ID) n = (size_t)snprintf(line, sizeof(line), "stall: t=%.2f player %s", g_clock, what);
    else n = (size_t)snprintf(line, sizeof(line), "stall: t=%.2f ai%d %s", g_clock, who, what);
    if (n >= sizeof(line)) n = sizeof(line) - 1;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

static const char *mate_name(int who, char *buf, size_t cap) {
    if (who == PL_ID) snprintf(buf, cap, "the player's car");
    else snprintf(buf, cap, "ai%d", who);
    return buf;
}

/* ~Shared Stall Waits A Lap (port.h; PORTING "AI: two cars of one stall"): the game lets a car decide its stop while
   another car of its pit is in the lane for their stall, served there or standing on it (its queue holds only for a
   stop asked and not yet in the lane, decide_pit), and its approach ignores a car standing at its own stall (sub_430A90),
   so the second car drives into the first. With the choice, a car whose decision has just asked for its stop (want_pit
   set by decide_pit or yel_pit_decision) while another car of its pit has asked for its own, is in the lane for the
   stall, is served or waits there, stands on the stall or is on its way out of it, asks nothing at this crossing: it
   decides again at the next one, a lap later. Not when its stop ends its session (a race's flag taken, a session's lap
   limit outside a race: it parks), nor when its fuel does not reach one more lap by the game's own estimate (f the laps
   of fuel 2 s past the line: coming in now it drives about one lap to its stall, a lap later about two; f >= 2 is
   F k >= 2.2 laps): then it comes in, and the lane's hold (hold_for_stall) keeps it short of its stall while the stall is
   taken. f the car's laps of fuel (fuel_laps, its own vehicle selected). */
static void stall_wait_lap(Bot *b, int f) {
    StallMate sm;
    char text[240], name[32];
    int j;
    if (!b->want_pit || !port_on(PORT_SHARED_STALL_WAITS)) return;
    if (g_race.race ? b->finished != 0 : b->sess_done) return;
    if (f < 2) return;
    for (j = -1; j < g_count; j++) {
        if (!stall_mate(b, j, &sm)) continue;
        if ((sm.stop >= 1 && sm.stop <= 3) || sm.at_stall || sm.leaving) {
            b->want_pit = 0;
            snprintf(text, sizeof(text), "waits a lap: %s of its pit (%d) has its stop (state %d%s%s), %d laps of fuel",
                     mate_name(sm.who, name, sizeof(name)), b->team, sm.stop, sm.at_stall ? ", at the stall" : "",
                     sm.leaving ? ", leaving it" : "", f);
            stall_note(b, text);
            return;
        }
    }
}

/* ~AI Weather Tyre Stops (port.h; PORTING "AI: rain tyres at a stop (the port's choice ~AI Weather Tyre Stops)"). The
   game's AI takes its rain compound at the session's preparation only (sub_4225A0: the last Wet Compound at w_on >=
   0.25, else its dry one; spec_meteo 6.1) and keeps it whatever the weather does. With the choice, an AI car (the
   player's under the AI too) changes at a stop between its dry compound and the rain compound the preparation would take
   (the game's names: Intermediate, Wet or Monsoon Compound), by three rules read from the files:
   - the tyre that grips more: the other compound is wanted only while its AI grip at the track's wetness on the path is
     the larger (spec_ia_pneus 3.4: AIGripMult x (D + (H - D) w), DryLatLong and WetLatLong of the TBC; the track's
     AIDryGrip to AIWetGrip factor is common to both). The two lines cross at the wetness where the rain tyre starts to
     win (0.27 for the one installed rain tyre, RallyWorld's SafetyCar_FiaGT, against its Soft Compound; the game's
     preparation takes it from 0.25); a TBC without a rain name never changes, nor one whose rain tyre grips less;
   - the stop pays (wx_pays): the time the better tyre gains over the laps left exceeds the stop's cost, so that a
     wetness near the crossing, or the last laps of a race, send nobody in;
   - the driver: its Aggression (its talent file's, which the game reads for the AI; a its share, 0..1) asks the gain to
     cover the stop (1 + WX_MARGIN a) times before rain tyres and (1 + WX_MARGIN (1 - a)) times before dry ones: the bold
     stay out longer on slicks as the rain comes and go back to them sooner as it dries, the careful the other way. */
#define WX_MARGIN 1.0f

/* The AI grip of compound k of vehicle v at the wetness w (spec_ia_pneus 3.4, without the track's common factor); with
   ~Slicks In The Wet a slick's at the speed spd (m/s, the car's lap's mean speed: wx_speed), as its tyre and its tables
   take it (phys_slick_table_ratio). */
static float wx_grip(const AiVeh *v, int k, float w, float spd) {
    float g = v->cmp[k].d + (v->cmp[k].h - v->cmp[k].d) * w;
    if (v->cmp[k].sw && w > 0) g *= phys_slick_table_ratio(w, v->cmp[k].sw_g, v->cmp[k].sw_s, spd);
    return g;
}

/* The car's mean speed over its last lap (the AIW's reference lap before it has one): the speed the weather's choice
   weighs a slick's wet grip at. */
static float wx_speed(const Bot *b) {
    float T = b->last_lap > 5.0f ? b->last_lap : ai_ref_lap(), L = track_lap_length();
    return T > 1.0f && L > 1.0f ? L / T : 0;
}

/* The wetness of car b's line (~Dry Line: what its wheels met over its last lap's length; else, and before it has
   rolled, the game's w_on), for its once-a-second grip, its tables and its weather's tyres. */
static float line_wet_of(const Bot *b) {
    return water_surface_present() && b->wline >= 0.0f ? b->wline : weather_wet_on();
}

/* The compound car b would rather have at the wetness w, -1 to keep its own: on a dry compound the rain one of the
   preparation, on a rain compound the dry one it had (wx_back), else the preparation's dry one; when it grips more. */
static int wx_want(const Bot *b, const AiVeh *v, float w) {
    int k = b->compound, to;
    if (!v->cmp || k < 0 || k >= v->ncmp) return -1;
    if (v->cmp[k].rain) to = b->wx_back >= 0 && b->wx_back < v->ncmp ? b->wx_back : v->cmp_dry;
    else to = v->cmp_wet;
    if (to < 0 || to >= v->ncmp || to == k || v->cmp[to].rain == v->cmp[k].rain) return -1;
    if (!(wx_grip(v, to, w, wx_speed(b)) > wx_grip(v, k, w, wx_speed(b)))) return -1;
    return to;
}

/* The laps left to the car when it decides (2 s past the line): in a race to the flag (a timed race: the time left over
   the reference lap, if fewer), outside one to its outing's planned stop (decide_pit's record, a lap earlier in a
   qualifying). */
static float wx_laps_left(const Bot *b) {
    float R;
    if (!g_race.race) return (float)(b->plan_lap[b->relay < 6 ? b->relay : 5] - (g_race.qualifying ? 1 : 0) - b->laps);
    R = (float)(session_laps() - b->laps);
    if (g_race.laps <= 0 && g_race.t_end > g_race.t_start && ai_ref_lap() > 1.0f) {
        float r = (g_race.t_end - g_clock) / ai_ref_lap();
        if (r < R) R = r;
    }
    return R;
}

/* No stop that does not pay: with R laps left at the decision the car drives this lap to its stall and R - 1 laps on
   the new tyres. Each set's grip is the AI's as the game computes it (spec_ia_pneus 3.3, 3.4): the fitted set at its
   wear (its wear curve's grip WG) and its warm-up (Theta0 + (1 - Theta0) Theta), the new set new but cold (Theta0 of its
   TBC, as the fitting leaves it; it warms in a few laps, so the gain is counted low), each times its compound's grip at
   the wetness. The gain a lap is the whole last lap T (on its tyres, about this wetness; the AIW's reference lap before
   it has one) scaled by the grip, a speed going as the square root of the grip: T (1 - sqrt(G_now / G_new)); the stop
   costs the pit branch at the lane's limit against the same length at its lap's mean speed (track_lap_length / T), plus
   the four tyres' fixed time (TireTime[1]). The stop is asked when (R - 1) x gain > cost x the driver's margin: near
   the end of a race, or for a compound that gains little, the car stays out (it still takes the wanted compound at a
   stop it makes for another reason, weather_service). */
static int wx_pays(const Bot *b, const AiVeh *v, int to, float w, float R, float *gain_out, float *cost_out) {
    float T = b->last_lap > 5.0f ? b->last_lap : ai_ref_lap(), L = track_lap_length(), lane = 0;
    float gf = 0, gt = wx_grip(v, to, w, wx_speed(b)) * v->cmp[to].cold, gain, cost = v->tire4, vmean, c0 = v->cmp[b->compound].cold;
    int i;
    *gain_out = *cost_out = 0;
    for (i = 0; i < 4; i++) gf += 0.25f * b->wg[i] * (b->warm[i] >= 1.0f ? 1.0f : c0 + (1.0f - c0) * b->warm[i]);
    gf *= wx_grip(v, b->compound, w, wx_speed(b));
    if (!(T > 1.0f) || !(gf > 0) || !(gt > 0)) return 0;
    gain = T * (1.0f - sqrtf(gf / gt));
    for (i = 0; g_lane_d && i < g_geo_n; i++) {
        if (g_lane_d[i] > lane) lane = g_lane_d[i];
    }
    vmean = L > 1.0f ? L / T : 0;
    if (lane > 0 && g_pit_ms > 0 && vmean > g_pit_ms) cost += lane * (1.0f / g_pit_ms - 1.0f / vmean);
    {
        /* The driver's margin (WX_MARGIN above). */
        float a = b->aggr / 0.95f;
        if (a < 0) a = 0;
        if (a > 1.0f) a = 1.0f;
        cost *= 1.0f + WX_MARGIN * (v->cmp[to].rain ? a : 1.0f - a);
    }
    *gain_out = gain;
    *cost_out = cost;
    return (R - 1.0f) * gain > cost;
}

/* The journal's lines of the weather's tyres ("wxtyre:"), with the others of the AI's journal. */
static void wx_note(const Bot *b, const char *what) {
    char line[320];
    size_t n;
    int who = (int)(b - g_bot);
    if (who == PL_ID) n = (size_t)snprintf(line, sizeof(line), "wxtyre: t=%.2f player lap %d %s", g_clock, b->laps, what);
    else n = (size_t)snprintf(line, sizeof(line), "wxtyre: t=%.2f ai%d lap %d %s", g_clock, who, b->laps, what);
    if (n >= sizeof(line)) n = sizeof(line) - 1;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

/* The decision 2 s past the line (decide_pit, after the game's rules, inside its pit's queue and before the shared
   stall's lap): a car whose rules left it out asks for its stop when its weather wants the other compound and the stop
   pays. Its vehicle's crew must change the four tyres ([PITMENU] lines for every wheel, not DamagedTiresOnly). */
static void weather_tyres(Bot *b) {
    const AiVeh *v = veh_of(b);
    float w, R, gain, cost;
    char text[240];
    int to;
    if (b->want_pit || !port_on(PORT_AI_WEATHER_TYRES) || v->tire_mask != 15 || v->damaged_only) return;
    if (g_race.race ? b->finished != 0 : b->sess_done) return;
    w = line_wet_of(b);
    to = wx_want(b, v, w);
    if (to < 0) return;
    R = wx_laps_left(b);
    if (!wx_pays(b, v, to, w, R, &gain, &cost)) {
        snprintf(text, sizeof(text), "stays out on %s (%s %.3f wants %s): %.1f laps left, %.2f s a lap at most against the stop's %.1f s",
                 v->cmp[b->compound].name, water_surface_present() ? "line w" : "w_on", w, v->cmp[to].name, R, gain, cost);
        wx_note(b, text);
        return;
    }
    b->want_pit = 1;
    b->wx_asked = 1;
    snprintf(text, sizeof(text), "asks for its stop: %s for %s (%s %.3f), %.1f laps left, %.2f s a lap at most against the stop's %.1f s",
             v->cmp[to].name, v->cmp[b->compound].name, water_surface_present() ? "line w" : "w_on", w, R, gain, cost);
    wx_note(b, text);
}

/* At its stall (begin_stop, the car loaded; before the service's time and its start): whatever asked for the stop, a car
   whose weather wants the other compound has it on its four wheels (the player's car under the AI through its crew's
   compound of each wheel, as the player's menu sets it: phys_pit_tyre, so that the car keeps it). */
static void weather_service(Bot *b) {
    const AiVeh *v = veh_of(b);
    char text[240];
    int to, w;
    if (!port_on(PORT_AI_WEATHER_TYRES) || v->tire_mask != 15 || v->damaged_only) {
        b->wx_asked = 0;
        return;
    }
    to = wx_want(b, v, line_wet_of(b));
    if (to < 0) {
        if (b->wx_asked) wx_note(b, "at its stall: its weather no longer wants other tyres, its own kept");
        b->wx_asked = 0;
        return;
    }
    if (v->cmp[to].rain) b->wx_back = b->compound;
    phys_ai_fit_compound(to);
    if (b == &g_bot[PL_ID]) {
        for (w = 0; w < 4; w++) phys_pit_tyre(w, to);
    }
    snprintf(text, sizeof(text), "at its stall: %s fitted for %s (%s %.3f)%s", v->cmp[to].name, v->cmp[b->compound].name,
             water_surface_present() ? "line w" : "w_on", line_wet_of(b),
             b->wx_asked ? "" : ", at a stop asked for another reason");
    wx_note(b, text);
    b->compound = to;
    b->svc_mask = 15;
    b->wx_asked = 0;
}

static void yel_pit_decision(Bot *b);

/* Decision 2 s after a line crossing. Fuel: stop when the laps of fuel are at most 2 plus the
   teammates carrying as little or less, and fewer than the laps left. Plan: the lap of the current
   relay is reached (one lap earlier in qualifying). In the session's phase 8 (a session over, a race's flag out) the
   car asks for the pits instead (sub_4316E0 -> sub_4277C0): finished at that crossing, it drives the rest of its lap to
   its stall, then its garage; a race's car that crossed just before the leader's flag asks too, is served and goes on.
   The pit's queue (sub_4314E0, spec_stands 3.4 a and b): every other car of its pit (stall_mate: the field's and the
   player's car, whoever drives it, whatever its state) whose laps of fuel are at most its own raises its fuel threshold
   by one; one whose stop is asked and not yet in the lane (state 1) makes it decide nothing at this crossing. Until 23
   November 2026 the port looked at the field alone (never at the player's car: the user's team-mate drove into his car
   at their stall), held the queue for a car in the lane too (states 1 and 2), counted no car in its garage and took the
   deciding car's laps per litre for every car. */
static void decide_pit(Bot *b) {
    StallMate sm;
    int f, m = 0, j, R;
    if (b->want_pit || b->to_box || b->state != ST_TRACK) return;
    if (g_race.phase == 8) {
        b->want_pit = 1;
        return;
    }
    f = fuel_laps(b->fuel);
    for (j = -1; j < g_count; j++) {
        if (!stall_mate(b, j, &sm)) continue;
        if (mate_fuel_laps(&sm) <= f) m++;
        if (sm.stop == 1) {
            char text[160], name[32];
            snprintf(text, sizeof(text), "decides nothing: %s of its pit (%d) has asked for its stop (the game's queue)",
                     mate_name(sm.who, name, sizeof(name)), b->team);
            stall_note(b, text);
            return;
        }
    }
    R = session_laps() - b->laps;
    if (f <= m + 2 && f < R) b->want_pit = 1;
    if (b == &g_bot[PL_ID]) {
        /* The player's car: the fuel rule alone (spec_controle_ia 4.3), its queue left for the pits (14); the port's
           weather tyres as the field's. */
        weather_tyres(b);
        stall_wait_lap(b, f);
        if (!b->want_pit) b->wx_asked = 0;
        if (b->want_pit && b->ystat == 10) b->yel = 14;
        return;
    }
    {
        /* The record of the current relay, the last one too (sub_4314E0 reads record j whatever j): the records past the
           planned stops hold the session's lap limit, so a qualifying's second outing comes in a lap before its limit;
           a practice's last outing (no limit) never by this rule. Then a car finished or disqualified comes in (status 1
           or 3: a session's lap limit reached outside a race). Until 18 November 2026 the port read the record of a
           planned relay only and never the status outside a race: masked while the last relay had 3 laps of fuel. */
        int due = b->plan_lap[b->relay < 6 ? b->relay : 5] - (g_race.qualifying ? 1 : 0);
        if (due <= b->laps) b->want_pit = 1;
        if (g_race.race ? b->finished == 1 : b->sess_done) b->want_pit = 1;
    }
    {
        /* Tyres: one wheel's wear grip under its AIPitThreshold. Damage: the mechanical state that says pit
           (spec_degats_ia). With a PitWindow W (laps since the last stop d): the damage counts only while d < W - 5,
           and the window itself sends the car in at d >= W - 1 if the fuel does not reach the end. */
        int worn = 0, k, d = b->laps - b->n0;
        for (k = 0; k < 4; k++) {
            if (b->wg[k] < b->wpit[k]) worn = 1;
        }
        if (b->window <= 0) {
            if (b->mech == 1 || worn) b->want_pit = 1;
        } else if ((f < R && d >= b->window - 1) || worn || (b->mech == 1 && d < b->window - 5)) {
            b->want_pit = 1;
        }
    }
    /* Pits open under a caution: the caution rules too; a car of the queue keeps the file law on its way in. */
    if (g_yel.state == 4) yel_pit_decision(b);
    /* ~AI Weather Tyre Stops: the weather's tyres, when nothing above asked for the stop. */
    weather_tyres(b);
    stall_wait_lap(b, f);
    if (!b->want_pit) b->wx_asked = 0;
    if (b->want_pit && b->ystat == 10) b->yel = 14;
}

/* Litres for the next relay (sub_4278F0, at the arrival): a relay j with j + 1 <= N (N the planned stops) is not the
   last, the fuel reaches the record j + 1 + 1.5 laps; the record N is the session's lap limit (every record past the
   planned ones keeps it, sub_42B940), so the last planned stop of a practice or the first of a qualifying fills for the
   session's end: a full tank without a lap limit. The last relay (j = N): to the flag + 1.5 laps in a race, to its own
   record outside one. Between 3 and 9000 laps, capped by the tank. Until 18 November 2026 the port counted the relay
   N - 1 as the last: the last outing of a practice left with 3 laps of fuel and came back after one lap, so no AI car
   was out at a practice's end (the user sees them finish their lap and take the pit lane to their garage in the game),
   and a qualifying's second outing had 3 laps of fuel instead of the session's laps. */
static float relay_fuel(const Bot *b) {
    AiVeh *const AV = veh_sel(b);
    float laps;
    if (b->relay + 1 <= b->plan_n) laps = (float)(b->plan_lap[b->relay + 1] - b->laps) + 1.5f;
    else if (g_race.race) laps = (float)(session_laps() - b->laps) + 1.5f;
    else laps = (float)(b->plan_lap[b->relay < 6 ? b->relay : 5] - b->laps);
    if (laps < 3.0f) laps = 3.0f;
    if (laps > 9000.0f) laps = 9000.0f;
    laps *= AV->q;
    /* Set through the fuel menu (spec_stands 3.8): the nearest step of FuelRange (min, step, count), at most the
       tank. */
    {
        float lo = phys_hdv("GENERAL", "FuelRange", 0, 0), step = phys_hdv("GENERAL", "FuelRange", 1, 0);
        int count = (int)phys_hdv("GENERAL", "FuelRange", 2, 0), k;
        if (step > 0 && count > 1) {
            k = (int)floorf((laps - lo) / step + 0.5f);
            if (k < 0) k = 0;
            if (k > count - 1) k = count - 1;
            laps = lo + (float)k * step;
        }
    }
    return laps < AV->cap ? laps : AV->cap;
}

/* What the crew does at the stall (spec_stands 3.8): the wheels of the tyre lines (DamagedTiresOnly: only a tread
   under 0.05 or a wheel gone), plus any such wheel anyway (Smart Pitcrew); the repair the damage needs (1 bodywork
   or a wing, 2 the suspension or a wheel), at most the [PITMENU] Damage options. */
/* The plan of a stop for a car of vehicle v (service_plan's; the crew's plan of the tyres before the stop reads it too,
   ai_crew_stop: nothing written). */
static void service_plan_of(const Bot *b, const AiVeh *v, int *mask, int *repair) {
    const AiVeh *const AV = v;
    int m = AV->tire_mask, w, need = 0, bad = 0, smart = settings_value("Smart Pitcrew", 1.0f) > 0;
    for (w = 0; w < 4; w++) {
        if (b->tread[w] < 0.05f) bad |= 1 << w;
    }
    if (b->wheels_off > 0) bad |= 15;
    if (AV->damaged_only) m &= bad;
    if (smart) m |= bad;
    if (b->mech >= 1 || b->dmg_x > 0) need = 1;
    if (b->wheels_off > 0) need = 2;
    if (need > AV->dmg_opts) need = AV->dmg_opts;
    *mask = m & 15;
    *repair = need > 0 ? need : 0;
}

static void service_plan(Bot *b, int *mask, int *repair) {
    service_plan_of(b, veh_sel(b), mask, repair);
}

/* Service time: fuel, the tyres changed and the repair, each split into a part done alongside the rest and a part in
   sequence. The time is the longest concurrent part plus all the sequential parts. Tyres: TireTime[0] for one or two,
   [1] for more, plus the longest of TireTime[2] w^4 per tyre (w = asin(v)/pi + 0.5); the concurrent candidate is
   1 + TireTime[3] of it. Damage: DamageTime[0], at least a wing's replacement when one is gone, and with the
   suspension DamageTime[2] x the severity (1 with a wheel gone), plus DamageTime[1] u. */
static float service_time(Bot *b, float from, float to, int mask, int repair) {
    AiVeh *const AV = veh_sel(b);
    float conc = 0, seq = 0, worst = 0, bp;
    int w, n = 0;
    b->svc_be = b->svc_bp = b->svc_bd = 0;
    b->svc_flow_dt = 0;
    if (to > from) {
        /* The draw u sets both the fuel's time and the start of its flow (FuelTime[2] + u FuelTime[1] after the
           service's start, sub_560670 +2080). */
        float u = unit_rand(), be = (to - from) / AV->fill + AV->insert + AV->remove + u * AV->fuel_rand;
        if (AV->fuel_conc * be > conc) conc = AV->fuel_conc * be;
        seq += (1.0f - AV->fuel_conc) * be;
        b->svc_be = be;
        b->svc_flow_dt = AV->insert + u * AV->fuel_rand;
    }
    for (w = 0; w < 4; w++) {
        float v, u, d;
        if (!((mask >> w) & 1)) continue;
        n++;
        v = unit_rand() * 2.0f - 1.0f;
        u = sim_asinf(v) / 3.14159265f + 0.5f;
        d = AV->tire_rand * u * u * u * u;
        if (d > worst) worst = d;
    }
    b->svc_tyres = 0;
    if (n > 0) {
        bp = worst + (n <= 2 ? AV->tire2 : AV->tire4);
        b->svc_tyres = bp;
        b->svc_bp = bp;
        if (1.0f + AV->tire_conc * bp > conc) conc = 1.0f + AV->tire_conc * bp;
        seq += (1.0f - AV->tire_conc) * bp;
    }
    if (repair > 0) {
        float bd = AV->dmg_t[0], sev = b->wheels_off > 0 ? 1.0f : 0;
        int wing = 0;
        float susp = 0;
        /* The car is loaded: begin_stop runs inside its step. */
        phys_damage_state(&wing, &susp);
        if (!(b->wheels_off > 0)) sev = susp;
        if (wing) bd = sim_fmaxf(bd, sim_fmaxf(AV->fwing_t, AV->rwing_t));
        if (repair >= 2) bd = sim_fmaxf(bd, AV->dmg_t[2] * sev);
        bd += AV->dmg_t[1] * unit_rand();
        b->svc_bd = bd;
        if (AV->dmg_t[3] * bd > conc) conc = AV->dmg_t[3] * bd;
        seq += (1.0f - AV->dmg_t[3]) * bd;
    }
    return conc + seq;
}

/* Another car of the lane's register closing in the pit lane behind this stall, within 55 m and above 2 m/s
   (sub_55D530). The register (sub_55DA60, from every car's waypoint step sub_425CC0) holds the human player too while
   his waypoint is on the pit branch (player: pl_register), and the player's car under the AI as an AI car. Until 23
   November 2026 the port looked at the human player only out of the pits, and never at the player's car under the AI. */
static int lane_busy_behind(const Bot *b, const float *player, float player_speed) {
    float fx, fz;
    int j;
    heading_fwd(b->stall_yaw, &fx, &fz);
    for (j = 0; j <= g_count; j++) {
        const float *pos;
        float sp, along, dx, dz;
        if (j < g_count || g_pl_ai) {
            const Bot *o = &g_bot[j < g_count ? j : PL_ID];
            /* A car past the exit's line is out of the lane's register (sub_55DA60 at event 5). */
            if (o == b || o->state != ST_PIT || o->lane_out || (j == g_count && !o->car)) continue;
            pos = o->pos;
            sp = o->speed;
        } else {
            if (!player) continue;
            pos = player;
            sp = player_speed;
        }
        dx = pos[0] - b->stall[0];
        dz = pos[2] - b->stall[2];
        along = dx * fx + dz * fz;
        if (along > -55.0f && along < 0 && sp > 2.0f && fabsf(-dx * fz + dz * fx) < 8.0f) return 1;
    }
    return 0;
}

/* ~Session End Like A Race (port.h, the user's choice): outside a race, once the session is over (phase 8), one of the
   field's cars coming out of the lane asks for the pits at once (advance), so every car finishes the lap it is on, comes
   in and parks. The player's car under the AI keeps the game's rule (spec_stands 12.5). */
static int end_like_race(const Bot *b) {
    return !g_race.race && g_race.phase == 8 && b != &g_bot[PL_ID] && port_on(PORT_SESSION_END_LIKE_RACE);
}

/* The end of a session outside a race (phase 8) holds a field's car that has not left its garage: it no longer goes out
   (garage_exit, exit_push), whatever ~Session End Like A Race. The real game, 27 November 2026 (the user's check of
   spec_stands 12.3 point 1, a practice as short as the rules allow, 12 AIs and more, 3 minutes past the end): a car that
   has not left its garage when the session ends cancels its outing and does not move. The functions read give no such
   guard (sub_55D530 reads no phase nor end time, state 13 of sub_42C020 and sub_427C50 neither; spec_stands 12.8): the
   rule is the observation's, which beats the reading. Until 27 November 2026 only the port's choice held them; at its
   value 0 a car in its wait with relays left went out once after the end. The player's car under the AI keeps the game's
   rule (handed over in its garage after the end, it goes out: the player's command). */
static int end_holds_garage(const Bot *b) {
    return !g_race.race && g_race.phase == 8 && b != &g_bot[PL_ID];
}

/* Test word "exitpush=D" (port tool; PORTING "AI: a car pushed off its garage's exit (the game's rule)"): outside a
   race, a car waiting in its garage (its garage exit allowed apart from the test of sub_55D530) leaves it at once when an
   AI car coming down the lane on the pit branch, above 2 m/s, is D to D + 2 m behind its stall along the stall's heading
   and within 8 m of it aside (lane_busy_behind's frame), so that the two meet at the garage's exit. Reads the other cars,
   writes only this one; a "lane: exitpush" line in the journal. */
static float g_exit_push;

void ai_test_exitpush(float gap) {
    g_exit_push = gap;
}

static int exit_push(const Bot *b) {
    float fx, fz;
    int j;
    if (!(g_exit_push > 0) || g_race.race || b->done || g_clock < b->garage_until || end_holds_garage(b)) return 0;
    heading_fwd(b->stall_yaw, &fx, &fz);
    for (j = 0; j < g_count; j++) {
        const Bot *o = &g_bot[j];
        float dx, dz, along;
        if (o == b || o->state != ST_PIT || o->lane_out || o->leaving || o->speed < 2.0f) continue;
        dx = o->pos[0] - b->stall[0];
        dz = o->pos[2] - b->stall[2];
        along = dx * fx + dz * fz;
        if (along <= -g_exit_push && along > -g_exit_push - 2.0f && fabsf(-dx * fz + dz * fx) < 8.0f) {
            char d[80];
            snprintf(d, sizeof(d), "ai%d %.1f m behind at %.1f m/s", j, -along, o->speed);
            lane_note(b, "exitpush", d);
            return 1;
        }
    }
    return 0;
}

/* Garage exit outside a race, tested every 4 s once the garage hold is over (state 13, sub_42C020). In the last quarter of
   the session the cars go out one by one 18 s apart; any test that does not give that is a 1 in 40 draw. First of all (sub_55D530),
   no exit while a car of the lane's register comes along the lane within 55 m behind above 2 m/s, one going to its
   garage left out (the test of a car leaving its stall, lane_busy_behind; no draw then). Until 18 November 2026 the port
   let a car out of its garage in front of a car coming down the lane. */
static int garage_exit(Bot *b, float clock, const float *player, float player_speed) {
    float span, prog;
    if (end_holds_garage(b)) return 0;
    if (b->done || clock < b->garage_until || clock < b->garage_test) return 0;
    b->garage_test = clock + 4.0f;
    if (lane_busy_behind(b, player, player_speed)) return 0;
    if (session_laps() <= b->laps + 2) return 0;
    span = (g_race.t_end > g_race.t_start) ? g_race.t_end - g_race.t_start : 3600.0f;
    if (span > 3600.0f) span = 3600.0f;
    if (span < 1.0f) span = 1.0f;
    prog = (clock - g_race.t_start) / span;
    /* From 75 % of the session (past its end the car is held, end_holds_garage, though nothing in sub_55D530 reads the
       phase, the end time or the exit light), a car goes out 18 s after the last exit allowed; within those 18 s it
       still has the 1 in 40 draw of the rest of the session (the spacing's sure exit needs a session under about 72 s,
       spec_stands 3.10 point 5). Until 22 November 2026 the port drew nothing there. */
    if (prog >= 0.75f && clock - g_last_out > 18.0f) {
        g_last_out = clock;
        return 1;
    }
    if (game_rand() % 40 == 0) {
        g_last_out = clock;
        return 1;
    }
    return 0;
}

static void park_home(Bot *b, const char *why);

/* World x, z of the car's AIW point: the origin plus Q in its body axes. */
static void bot_ref(const Bot *b, float out[2]) {
    float q[2];
    phys_aiw_q(b->front_z, q);
    out[0] = b->pos[0] + q[0] * b->rot[0] + q[1] * b->rot[6];
    out[1] = b->pos[2] + q[0] * b->rot[2] + q[1] * b->rot[8];
}

/* A finished car that reaches its stall ends its race in its garage. */
static void park_home(Bot *b, const char *why) {
    float from[3];
    memcpy(from, b->pos, sizeof(from));
    b->state = ST_GARAGE;
    b->speed = 0;
    b->to_box = 0;
    b->want_pit = 0;
    b->leaving = 0;
    b->yaw = b->home_yaw;
    yaw_rot(b->yaw, b->rot);
    b->stall_d = 0;
    phys_place_aiw(b->home, b->yaw, b->front_z);
    phys_halt();
    phys_pose(b->pos, b->rot);
    if (why) ai_reloc_note(bot_who(b), why, from, b->pos, 0);
}

/* Outside a race, the service at the stall over: the car goes to its garage (sub_563220 -> sub_427AC0: state 12, placed
   in its garage at the next tick by sub_42C020; a car finished or out of relays waits there, state 0, for good), off
   its jacks, the crew's work owed to its next step (fuel, tyres, repair: begin_stop). The car's buffer is the live car
   for the move (as the jacks' step), saved after it. */
static void serve_home(Bot *b) {
    static const float down[4] = {0, 0, 0, 0};
    if (!b->car) {
        b->state = ST_GARAGE;
        b->svc_jacks = 0;
        return;
    }
    phys_state_use(b->car);
    if (b->svc_jacks) phys_ai_jacks(down);
    b->svc_jacks = 0;
    /* The end of the service sets the tank to the target (sub_563220), the flow having reached it. */
    if (b->svc_flow) {
        phys_set_fuel(b->fuel_target > 0 ? b->fuel_target : veh_of(b)->cap);
        b->fuel = phys_fuel();
    }
    park_home(b, "garage-service");
    phys_state_save(b->car);
    /* The player's car with its scoring status not 0 (a session over, a qualifying's laps done): event 6 hands it back
       to the player in its garage (sub_480D90). With status 0 (a stop for fuel before the end) the AI keeps it there,
       waiting for the rest of the session (begin_stop). */
    if (b == &g_bot[PL_ID] && g_race.player_status != 0) g_pl_home = 1;
}

static void sc_arrive(Bot *b);

/* The pit jacks of a service at time t since it began (sub_563220 as a landmark), A and B the tyre times of one or two
   wheels and of more (TireTime[0] and [1]); each lift goes from 0 to 0.096 m in 0.6 s:
   - all four tyres or the front pair asked: the front wheels from 0.2 s, down at A;
   - all four or the rear pair: the rear wheels from B - A + 1.0 s, down at B;
   - the left pair or a left wheel: the left wheels from B - A + 0.6 s, down at B;
   - the right pair or a right wheel: the right wheels from 0.6 s, down at A;
   and nothing once the tyres' part of the service is over (their time and its random delay). The law is the game's as
   it stands: with one left tyre asked, B - A + 0.6 s can come after the end of that part, and the car is never
   lifted. The tyre lines are the service's: the vehicle's offered ones (tire_menu) for an AI's own stop, those the player's
   service applied for a service the AI took over (svc_lines). */
static int svc_menu(const Bot *b, const AiVeh *v) {
    return b->svc_kept ? b->svc_lines : v->tire_menu;
}

static void jack_lifts(const AiVeh *v, int menu, float t, float tyres, float l[4]) {
    const float up = 0.096f, a = v->tire2, bb = v->tire4;
    float r;
    l[0] = l[1] = l[2] = l[3] = 0;
    if (!(t < tyres)) return;
    if ((menu & 3) && t < a) {
        r = (t - 0.2f) / 0.6f;
        if (r > 0) l[0] = l[1] = up * sim_fminf(r, 1.0f);
    }
    if ((menu & 5) && t < bb) {
        r = (t - (bb - a + 1.0f)) / 0.6f;
        if (r > 0) l[2] = l[3] = up * sim_fminf(r, 1.0f);
    }
    if ((menu & (8 | 32 | 128)) && t < bb) {
        r = (t - (bb - a + 0.6f)) / 0.6f;
        if (r > 0) l[0] = l[2] = up * sim_fminf(r, 1.0f);
    }
    if ((menu & (16 | 64 | 256)) && t < a) {
        r = (t - 0.6f) / 0.6f;
        if (r > 0) l[1] = l[3] = up * sim_fminf(r, 1.0f);
    }
}

/* Each wheel's lifted window of a car's service as jack_lifts lifts it (the port's animated crew: the clock its lift is
   full, the clock it drops: the end of its line or of the tyres' part), for the tyres of mask; a wheel not changed keeps
   down <= up; lifted[w]: the law lifts it (one left tyre asked can leave it down: then the tyres' part as its window). */
static void bot_jack_windows(const Bot *b, int mask, float up[4], float down[4], int lifted[4]) {
    const AiVeh *v = veh_of(b);
    const float a = v->tire2, bb = v->tire4, T = b->svc_t0, end = b->svc_t0 + b->svc_tyres;
    const int menu = svc_menu(b, v);
    int w;
    for (w = 0; w < 4; w++) {
        up[w] = 1e9f;
        down[w] = -1e9f;
        lifted[w] = 0;
    }
    if (!(b->svc_tyres > 0)) {
        for (w = 0; w < 4; w++) up[w] = down[w] = 0;
        return;
    }
#define CREW_JACK(wheels, start, until)                                     \
    do {                                                                    \
        for (w = 0; w < 4; w++) {                                           \
            if (!(((wheels) >> w) & 1)) continue;                           \
            up[w] = sim_fminf(up[w], T + (start) + 0.6f);                   \
            down[w] = sim_fmaxf(down[w], sim_fminf(T + (until), end));      \
        }                                                                   \
    } while (0)
    if (menu & 3) CREW_JACK(3, 0.2f, a);
    if (menu & 5) CREW_JACK(12, bb - a + 1.0f, bb);
    if (menu & (8 | 32 | 128)) CREW_JACK(5, bb - a + 0.6f, bb);
    if (menu & (16 | 64 | 256)) CREW_JACK(10, 0.6f, a);
#undef CREW_JACK
    for (w = 0; w < 4; w++) {
        if (!((mask >> w) & 1)) {
            up[w] = 1e9f;
            down[w] = -1e9f;
        } else if (!(down[w] > up[w])) {
            /* Never lifted by the game's law (one left tyre asked): the tyre's part as its window. */
            up[w] = T + 0.8f;
            down[w] = end;
        } else {
            lifted[w] = 1;
        }
    }
}

static AiStopHook g_stop_hook;

void ai_stop_hook(AiStopHook fn) {
    g_stop_hook = fn;
}

/* ~Pit Crew Sets The Minimum Stop (port.h; race.c's hook, crew_min_stop): the service just timed given to the crew, which
   may make it wait for its men's gestures: a later release, a wheel's jacks held up longer (only a wheel the law lifts),
   the fuel's flow started later, its length kept. Without the hook (or the choice off, the hook then leaving the
   times), nothing changes. The car is loaded: begin_stop runs inside its step. */
static void stop_crew_times(Bot *b) {
    AiStopTimes t;
    int w;
    memset(b->svc_hold, 0, sizeof(b->svc_hold));
    b->crew_mask = b->svc_mask;
    bot_jack_windows(b, b->svc_mask, t.up, t.down, t.lifted);
    memcpy(b->svc_down0, t.down, sizeof(b->svc_down0));
    memcpy(b->svc_lifted, t.lifted, sizeof(b->svc_lifted));
    if (b != &g_bot[PL_ID]) {
        /* its wheel centres from R as the crew places its men (the car loaded) */
        PhysRival r;
        float q[2];
        memset(&r, 0, sizeof(r));
        phys_state_rival(0, &r);
        phys_aiw_q(b->front_z, q);
        for (w = 0; w < 4; w++) {
            b->crew_wheel[w][0] = r.wc[w][0] - q[0];
            b->crew_wheel[w][1] = r.wc[w][1];
            b->crew_wheel[w][2] = r.wc[w][2] - q[1];
        }
    }
    if (!g_stop_hook) return;
    t.index = b == &g_bot[PL_ID] ? -1 : (int)(b - g_bot);
    t.t0 = b->svc_t0;
    t.until = b->stop_until;
    t.flow_t0 = b->svc_flow_t0;
    t.flow_end = b->svc_flow_t0 - 1.0f;
    if (b->svc_flow) {
        const AiVeh *v = veh_of(b);
        float to = b->fuel_target > 0 ? b->fuel_target : v->cap;
        if (v->fill > 0 && to > b->svc_from + 0.05f) t.flow_end = b->svc_flow_t0 + (to - b->svc_from) / v->fill;
    }
    t.call = b->crew_on ? b->crew_call : -1.0f;
    t.app = b->crew_on ? b->crew_app : -1.0f;
    memcpy(t.stall, b->stall, sizeof(t.stall));
    t.stall_yaw = b->stall_yaw;
    memcpy(t.home, b->home, sizeof(t.home));
    for (w = 0; w < 4; w++) t.hold[w] = 0;
    g_stop_hook(&t);
    if (t.until > b->stop_until) b->stop_until = t.until;
    if (b->svc_flow && t.flow_t0 > b->svc_flow_t0) b->svc_flow_t0 = t.flow_t0;
    for (w = 0; w < 4; w++) {
        if (t.down[w] > t.up[w] && t.hold[w] > t.down[w]) b->svc_hold[w] = t.hold[w];
    }
}

/* The port's animated crew of an AI car (ai_crew_stop): called once the car is in the lane for its stall (the game's
   state 2 of a stop), until it is back on the track or in its garage; the car's approach when its point R comes within
   30 m of its stall's mark, as the player's crew's lollipop man waves it in; its wheel centres from R at the call (the
   car loaded: its step). Nothing of the simulation reads these. */
static int stall_taken_by(const Bot *b, int *state);

static void crew_track(Bot *b, float clock) {
    int heading = b->state == ST_PIT && !b->outbound && (b->stop_wp >= 0 || b->to_box), w;
    /* ~Shared Stall Waits A Lap: a car that will hold short of its taken stall (hold_for_stall) calls its crew once the
       stall is free, not while another car of its pit and that car's crew are there. */
    if (heading && !b->crew_on && !(port_on(PORT_SHARED_STALL_WAITS) && b->stop_wp >= 0 && !b->to_box && stall_taken_by(b, 0) >= 0)) {
        PhysRival r;
        float q[2];
        b->crew_on = 1;
        b->crew_call = clock;
        b->crew_app = -1.0f;
        memset(&r, 0, sizeof(r));
        phys_state_rival(0, &r);
        phys_aiw_q(b->front_z, q);
        for (w = 0; w < 4; w++) {
            b->crew_wheel[w][0] = r.wc[w][0] - q[0];
            b->crew_wheel[w][1] = r.wc[w][1];
            b->crew_wheel[w][2] = r.wc[w][2] - q[1];
        }
    }
    if (b->crew_on && heading && b->crew_app < 0) {
        float ref[2], dx, dz;
        bot_ref(b, ref);
        dx = b->stall[0] - ref[0];
        dz = b->stall[2] - ref[1];
        if (dx * dx + dz * dz < 900.0f) b->crew_app = clock;
    }
}

/* The service's start (sub_560670, at the stop's first tick, whatever the car and the session; spec_stands 11.3): each
   changed wheel's tyre made new (sub_5A0870: tread 1, cold), the repair of the car's menu done, and the car's tables
   built again at once, as the game rebuilds them after a tyre change; only the fuel flows during the service. The
   real game's recordings 035, 037 and 039 (the player's car under the AI at Brianza_JR): the four tyres' wear at 1.0
   in the 1/40 s the car is set on its stall. Until 23 November 2026 the port did them at the car's next step after
   its stop (need_service): never, for a car served outside a race and parked in its garage for good (the player's
   car under the AI kept its worn tyres there). The car is loaded: begin_stop runs inside its step. */
static void service_start(Bot *b) {
    if (b->svc_mask) phys_new_tyres(b->svc_mask);
    if (b->svc_repair) phys_ai_repair(b->svc_repair);
    if (b->svc_mask || b->svc_repair) {
        perf_build(&b->perf);
        PT = &b->perf;
        phys_ai_take_redo();
    }
}

static void begin_stop(Bot *b) {
    float target;
    int ends;
    if (b == &g_bot[SC_I]) {
        /* The safety car at its place ([AUX] 1): parked, no longer leading. */
        sc_arrive(b);
        return;
    }
    /* A stop at the stall or back to the garage: one more pit stop in the results. */
    results_pit(b->slot);
    /* The approach's stall distance back to 0 (sub_429D50 at the stop, 0x42A290). */
    b->stall_d = 0;
    /* its own service: the jacks' law on its vehicle's tyre lines */
    b->svc_kept = 0;
    /* In a race a car whose scoring status is not 0 (finished, disqualified) has a stop of 0 s (sub_422C60, read by
       sub_560670) and the end of the stop puts it in its garage for good (sub_563220 -> sub_4292C0 event 6 ->
       sub_480D90). The player's car under the AI is no exception: its status is the player's (race.c's), and
       sub_480D90 gives it back to the player there (ai_player_home). Until 21 November 2026 the port read only the
       field's flag here: the player's car under the AI, past the flag, had its full service at the stall and went back
       on the track, lap after lap. */
    if (b == &g_bot[PL_ID] && g_race.race && g_race.player_status != 0) {
        g_pl_home = 1;
        park_home(b, "garage-finished");
        return;
    }
    if (b->finished) {
        b->finished = 2;
        park_home(b, "garage-finished");
        return;
    }
    /* A gearbox stuck in its gear ends the race at the stall (sub_4278F0 and sub_422C60 as landmarks): put away, its
       retirement recorded with the car's reason (2, the gearbox, unless another failure came first). The car is
       loaded: begin_stop runs inside its step. */
    if (g_race.race && phys_ai_box_stuck()) {
        b->retired = 2;
        b->done = 1;
        b->dnf_why = phys_dnf_reason() ? phys_dnf_reason() : 2;
        b->rec = REC_NONE;
        park_home(b, "garage-retired");
        return;
    }
    /* Outside a race every stop ends the outing in the garage, not out of it before 180 s from the arrival (sub_4278F0;
       qualifying: done when fewer than 3 laps are left). The crew serves the car as at any stop (sub_560670: fuel for the
       next relay, taken out down to it except in a qualifying, the tyres and the repair of the car's menu, its random
       delays drawn), done when the car next leaves its garage. A stop of a relay whose record has the flag 8 (every
       planned outing of a practice, warm-up or test day, a qualifying's first) lasts 0 s (sub_422C60): the car goes to its
       garage at once. Without it (the last outing, a qualifying's second, a learning test day, the player's car under
       the AI) the service takes its time at the stall, jacks and all, then the car goes to its garage (sub_427AC0: state
       12, placed there at the next tick, sub_42C020; serve_home). The last relay or a session over ends the session for
       the car. Until 18 November 2026 every stop outside a race went to the garage at the arrival, without the tyres or
       the repair.
       The player's car under the AI (read again on 21 November 2026, recording 032 of the real game): the arrival's
       sub_4278F0 does nothing for it (sub_47FC20: no fuel of a relay, no 180 s wait), the end of its service puts it in
       its garage like any car (state 12, then 13), and state 13 sends it to state 0 there when its relay index is past
       its planned stops (j > N). The game never writes N or the records for that car (sub_42B940 plans only a car of
       type 1, and sub_480D90 makes the player's car type 0 before it plans) and its vehicle is allocated without being
       cleared (operator new, sub_481AA0), so N is whatever the memory held: the port takes the value of fresh memory,
       0, and the car waits in its garage for the rest of the session, as plan_end and plan_n at 0 give here. */
    if (b == &g_bot[PL_ID]) g_pl_stops++;
    if (!g_race.race) {
        float svc;
        ends = b->relay < 6 && b->plan_end[b->relay];
        target = b == &g_bot[PL_ID] && g_pl_fuel_to >= 0 ? g_pl_fuel_to : relay_fuel(b);
        if (g_race.qualifying && target < b->fuel) target = b->fuel;
        b->n0 = b->laps;
        b->relay++;
        /* Its session is over for the car (state 0 in its garage until the next session) with its scoring status not 0
           at the end of the stop (sub_4292C0 event 6 -> sub_480D90: a crossing after the end or at the lap limit
           finished it), its relays used (j > N, state 13), or a qualifying's laps done (sub_427AC0: L <= n + 2). With
           the status 0 the session's end itself changes nothing (sub_488900 only sets the phase 8): a car that came in
           after the end without crossing the line since keeps its relays and its way out (garage_exit). Until
           22 November 2026 the port ended the car's session at any stop after the end. */
        if (!ends || (b == &g_bot[PL_ID] ? g_race.player_status : bot_status(b)) != 0 || b->relay > b->plan_n ||
            (g_race.qualifying && session_laps() <= b->laps + 2)) b->done = 1;
        b->fuel_target = target;
        b->need_fuel = 1;
        b->garage_until = g_clock + 180.0f;
        b->garage_test = 0;
        if (b == &g_bot[PL_ID]) {
            b->svc_mask = g_pl_mask;
            b->svc_repair = g_pl_repair;
        } else {
            service_plan(b, &b->svc_mask, &b->svc_repair);
        }
        weather_service(b);
        b->need_service = 1;
        svc = service_time(b, b->fuel, target, b->svc_mask, b->svc_repair);
        service_start(b);
        if (ends) {
            park_home(b, "garage-stop");
            return;
        }
        b->stop_until = g_clock + svc;
    } else {
        target = b == &g_bot[PL_ID] && g_pl_fuel_to >= 0 ? g_pl_fuel_to : relay_fuel(b);
        if (target < b->fuel) target = b->fuel;
        b->fuel_target = target;
        b->n0 = b->laps;
        /* A planned relay moves on (the last relay of a race stays). */
        if (b->relay < b->plan_n) b->relay++;
        if (b == &g_bot[PL_ID]) {
            /* The player's car: the service of the player's pit menu (the game's service reads the team's menu,
               spec_controle_ia 4.4). */
            b->svc_mask = g_pl_mask;
            b->svc_repair = g_pl_repair;
        } else {
            service_plan(b, &b->svc_mask, &b->svc_repair);
        }
        weather_service(b);
        b->stop_until = g_clock + service_time(b, b->fuel, target, b->svc_mask, b->svc_repair);
        service_start(b);
    }
    b->svc_t0 = g_clock;
    b->svc_jacks = 1;
    /* The fuel during the service (sub_560670, sub_563220; real game, recording 032: 2.36 to 51.1 L at 12 L/s): a
       target above the tank flows in at FuelTime[0] L/s from FuelTime[2] + u FuelTime[1] after the start, up to the
       target (set exactly at the end, need_fuel); a target below it (outside a qualifying and a race) is set at once at
       the start. Until 22 November 2026 the port put the whole fuel in at the car's next step after its stop. The car is
       loaded: begin_stop runs inside its step. */
    if (!(target > 0)) target = veh_of(b)->cap;
    b->svc_from = b->fuel;
    b->svc_flow = target > b->fuel;
    b->svc_flow_t0 = g_clock + b->svc_flow_dt;
    if (target < b->fuel) {
        phys_set_fuel(target);
        b->fuel = phys_fuel();
    }
    stop_crew_times(b);
    {
        float from[3];
        memcpy(from, b->pos, sizeof(from));
        b->state = ST_STOP;
        b->speed = 0;
        b->to_box = 0;
        b->want_pit = 0;
        b->leaving = 0;
        b->yaw = b->stall_yaw;
        yaw_rot(b->yaw, b->rot);
        phys_place_aiw(b->stall, b->yaw, b->front_z);
        phys_halt();
        phys_pose(b->pos, b->rot);
        ai_reloc_note(bot_who(b), "stall", from, b->pos, 0);
    }
}

static int lane_entry(void);
static float track_heading(const TrackPoint *p);
static int parity_line(int grid, int pole_side);
static void pose_now(const Bot *b, float pos[3], float rot[9]);

/* The main point opens onto the pit lane: its pit branch leads back to the main loop. A stub that ends in itself
   (a stall or marker point hung on a main point before the real entry) would trap the car. */
/* The door with the lane's index given (the braking walk passes its own, taken on the steps' thread). */
static int lane_door_of(int w, const TrackPoint *p, int lane_in) {
    return p->pit_to >= 0 && (w == lane_in || lane_in < 0);
}

static int lane_door(int w, const TrackPoint *p) {
    return p->pit_to >= 0 && lane_door_of(w, p, lane_entry());
}

/* The pit exit's line crossed (the trigger XPITOUT of the scene: the game's message PITSTOP with the code -25,
   sub_482890, for the field's slots 0 to 103, the safety car never). Event 5 to the controller (sub_4292C0): a car that
   drives (its state not 0: the port's lane states and its cars on the track, the formation's and the caution's modes
   run through the lane) has two settings back to (2 ; 1) (port: none); out of the rolling formation (states 17 and
   20), under no caution beyond its pending state (yellow <= 1), its line asked by a forced request at 0.005 a tick, 9
   when its stall is on the + side, else 7 (one driving line: refused, it keeps 8), and its state the free race's (6:
   a 24 or a 25 leaves the formation's mode here, its grid slot still aimed, 0x57BC, which only the approach's end and
   the placements clear), else the caution's queue (21: the port's caution keeps its own states); in every case its
   line speed 500 (the lane's limit Vp lifted: it accelerates from here, not from the end of the pit branch), the
   lateral offset forced to 0, the approach disarmed, out of the lane's register. Until 21 November 2026 the port left
   its 24 and 25 alone and asked no line for a car of the track's state (the player's car handed to the AI in its garage
   during the reconnaissance of a formation's race went round in 25). Then the lane's exit for its pit object (sub_560490): a car marked in the pits leaving under
   the exit's red light in a race, with Flag Rules, is disqualified, without a message (spec_drapeaux_joueur 3.13); the
   mark goes. Until 18 November 2026 the port lifted the limit and made that check only where the pit branch meets the
   main line: its cars kept the pit speed to the end of the branch (Brianza_JR: 260 m past the exit's line; the user's
   Montreal: further). */
static int line_ask(Bot *b, int line, float rate, int forced, float hold);

/* The way out of a stall (the game's state 19, sub_42C020) sets its line at each tick, without a fade (sub_427DF0: the
   start-lane offset cleared when the line changes): on a pit branch the pitlanepaths line, or the inside line 7 when that
   line's latitude at the aimed waypoint + 4.5 m reaches the current waypoint's right road edge (+0x94, from the line
   point); on the main loop the inside line - 3.5 m (6); with one driving line, outside the formation's phase, the dry
   line 8. Until 21 November 2026 the port set none there (the dry line of choose_line). */
static void exit_line(Bot *b) {
    TrackPoint cur, aim;
    int line;
    if (b->wp < 0 || !wp_line(b->wp, &cur)) return;
    if (cur.branch == 0) {
        line = 6;
    } else {
        const TrackPoint *a = (b->aim_ok && wp_line(b->aim_wp, &aim)) ? &aim : &cur;
        float hi = (cur.width_r > 0.5f ? cur.width_r : 50.0f) - 1.5f;
        line = line_lat(a, g_pit_path) - a->dry + 4.5f < hi ? g_pit_path : 7;
    }
    if (g_lines <= 1 && g_race.phase != 3) line = 8;
    b->fade_w = 0;
    if (b->line != line) {
        b->start_off = 0;
        b->line = line;
    }
}

static void pit_out_line(Bot *b) {
    /* Its stop state back to 0 (sub_560490): past this line it has not come in by XPITIN any more. */
    b->lane_entry = 0;
    if (b->state == ST_PIT || b->state == ST_TRACK) {
        if (b->state == ST_PIT) b->lane_out = 1;
        b->force_on = 0;
        if (b->form != 17 && b->form != 20 && g_yel.state <= 1) {
            TrackPoint lane;
            float side = -1.0f;
            if (b->stop_wp >= 0 && wp_line(b->stop_wp, &lane)) side = point_lat(&lane, b->stall);
            line_ask(b, side > 0 ? 9 : 7, 0.005f, 1, -1.0f);
            b->form = 0;
        }
    }
    if (b->pit_mark) {
        b->pit_mark = 0;
        /* The player's car under the AI is judged on the car's own mark of the pits by race.c (timing): one vehicle,
           one mark. */
        if (g_race.race && !g_pit_open && g_race.flag_rules >= 1 && !b->finished && b != &g_bot[PL_ID]) {
            b->dq = 1;
            b->finished = 1;
            b->finish_at = g_clock + 2.0f;
        }
    }
}

/* Into the grid slot's one-point branch, from the main point it hangs from (sub_4215B0: the car's wanted branch 0x5904,
   that of its slot while one is aimed at). The car's step (advance) and its walk (walk_follow_next) both take it. */
static int slot_into(int armed, int stub, int slot, const TrackPoint *p) {
    return armed && stub && slot >= 0 && p->pit_to == slot;
}

static void advance(Bot *b) {
    TrackPoint p;
    if (b->to_box) {
        begin_stop(b);
        return;
    }
    if (b->wp < 0 || !wp_line(b->wp, &p)) return;
    if (b->state == ST_TRACK && b->want_pit && lane_door(b->wp, &p)) {
        /* On the pit branch, still the game's state 8 (lane_state8) until the XPITIN line (lane_entry, ai_tick). */
        b->wp = p.pit_to;
        b->state = ST_PIT;
        b->lane_out = 0;
        b->outbound = 0;
        b->to_box = 0;
        b->pit_mark = 1;
        return;
    }
    if (b->state == ST_TRACK && slot_into(b->slot_armed, b->slot_stub, b->slot_wp, &p)) {
        /* To its grid slot's point (its own next: the car stays there). */
        b->wp = p.pit_to;
        return;
    }
    /* A slot without its branch (~AI Parks On Its Grid Slot): past the point it is taken to hang from, the car is in the
       slot's branch, its walk ending on the slot; its own waypoints go on along the main loop. */
    if (b->state == ST_TRACK && b->slot_armed && !b->slot_stub && b->slot_wp >= 0 && b->wp == b->slot_wp) b->slot_in = 1;
    if (p.next < 0) return;
    b->wp = p.next;
    if (b->state == ST_PIT && !b->outbound && !b->to_box) {
        /* Out of the lane without stopping (the stall was missed): back on the track, the request still holds. */
        TrackPoint n;
        if (wp_line(b->wp, &n) && n.branch == 0) {
            /* Its state 9 meets the main line (sub_42C020): its next entry starts again from the state 8. */
            b->state = ST_TRACK;
            b->lane_entry = 0;
        }
    }
    if (b->state == ST_PIT && b->outbound) {
        /* Out of the lane: on the track, whatever the pit exit's light (spec_nombre_adversaires 6.5: the game holds no AI
           car at a closed exit; until 15 November the port held it there, put back to its state before the step that
           crossed the exit and stopped dead: "pit-exit-hold" in the relocations' journal). */
        TrackPoint n;
        if (wp_line(b->wp, &n) && n.branch == 0) {
            /* The game's state 9 meeting the main line (sub_42C020): the free race. The exit's check under the red light
               is the exit line's (pit_out_line, sub_560490), with the mark of the pits: only a car marked in the pits
               (one that left a grid slot is not: the rolling start from the pit lane at Orchard_Lake_Oval,
               Jacksonville500 and Joesville_Speedway; before 16 November (night) the whole field was disqualified at the
               exit). A scene without XPITOUT ("No pit-out poly found") has no such line: the game checks nothing there. */
            b->state = ST_TRACK;
            b->outbound = 0;
            b->lane_entry = 0;
            /* ~Session End Like A Race: out of the lane after the session's end, the car comes in at its first pit entry
               (the lap it is on, its out lap), as a car on the track at the end finishes its lap and comes in. In the
               game such a car is finished at its out lap's crossing and asks for the pits at the next one, a lap later
               (spec_stands 12.5). */
            if (end_like_race(b)) b->want_pit = 1;
        }
    }
}

static int choose_gear(void) {
    return phys_ai_gear();
}

static void line_request(Bot *b, int line, float rate);

/* Geometry of a waypoint for the lateral law. Latitudes are counted from the waypoint centre (wp_pos), as
   everywhere in this file; rFactor counts them from the line point E, which only shifts every value by the
   point's dry latitude. */
typedef struct WpG {
    TrackPoint p;
    float perp[3];   /* wp_perp, unit */
    float dir[3];    /* unit, line point E to the next line point */
    float len;       /* |next E - E|, 3D */
    float road_lo, road_hi; /* road edges less 1.5 m (wp_width 1 and 2) */
    float far_lo, far_hi;   /* far edges less 1.5 m (wp_width 3 and 4) */
} WpG;

/* A waypoint's road band from wp_pos (the game's widths +0x90, +0x94, counted from the line point: the AIW's road widths
   less 1.5 m; 50 m without one). Written once for the lateral law (wp_geom) and the braking walk (plan_walk). */
static void road_band(const TrackPoint *p, float *lo, float *hi) {
    float wl = p->width_l > 0.5f ? p->width_l : 50.0f, wr = p->width_r > 0.5f ? p->width_r : 50.0f;
    *lo = -(wl - 1.5f);
    *hi = wr - 1.5f;
}

static int wp_geom(int idx, WpG *g) {
    TrackPoint n;
    float d, wl, wr, fl, fr;
    if (idx < 0 || !wp_line(idx, &g->p)) return 0;
    d = sqrtf(g->p.px * g->p.px + g->p.py * g->p.py + g->p.pz * g->p.pz);
    if (d > 1.0e-6f) {
        g->perp[0] = g->p.px / d;
        g->perp[1] = g->p.py / d;
        g->perp[2] = g->p.pz / d;
    } else {
        g->perp[0] = 1.0f;
        g->perp[1] = g->perp[2] = 0;
    }
    g->len = 0;
    g->dir[0] = g->dir[1] = g->dir[2] = 0;
    if (g->p.next >= 0 && g->p.next != idx && wp_line(g->p.next, &n)) {
        float v[3] = {n.x - g->p.x, n.y - g->p.y, n.z - g->p.z};
        g->len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (g->len > 1.0e-4f) {
            g->dir[0] = v[0] / g->len;
            g->dir[1] = v[1] / g->len;
            g->dir[2] = v[2] / g->len;
        }
    }
    wl = g->p.width_l > 0.5f ? g->p.width_l : 50.0f;
    wr = g->p.width_r > 0.5f ? g->p.width_r : 50.0f;
    fl = g->p.far_l > 0.5f ? g->p.far_l : wl;
    fr = g->p.far_r > 0.5f ? g->p.far_r : wr;
    road_band(&g->p, &g->road_lo, &g->road_hi);
    g->far_lo = -(fl - 1.5f);
    g->far_hi = fr - 1.5f;
    return 1;
}

/* The next waypoint the car will follow: the pit branch when it has chosen the pits, its grid slot's point when it aims
   at it. The braking walk follows the same
   rule from its inputs (walk_follow_next): a change here goes there too, and a field of the car it comes to read into
   WalkIn. */
static int follow_next(const Bot *b, const TrackPoint *p, int cur) {
    if (b->state == ST_TRACK && b->want_pit && lane_door(cur, p)) return p->pit_to;
    if (slot_into(b->slot_armed, b->slot_stub, b->slot_wp, p)) return p->pit_to;
    return p->next >= 0 && p->next != cur ? p->next : -1;
}

/* The car crosses the line of waypoint w: remember where (the car's point R projected on E + perp t) and the
   length of that waypoint's segment. The aim fraction is the distance from that point over that length. The waypoint
   step measures the car by R (sub_595520, spec_steer 3.8 bis), at its nose: until 19 November 2026 the port took the
   origin of the car, behind it (R is 2.08 m ahead of the CG on the BMW F1 2007), and aimed that much nearer. */
static void mark_pass(Bot *b, int w) {
    WpG g;
    float t;
    if (!wp_geom(w, &g)) return;
    t = (b->ref[0] - g.p.x) * g.perp[0] + (b->ref[1] - g.p.y) * g.perp[1] + (b->ref[2] - g.p.z) * g.perp[2];
    b->pass_q[0] = g.p.x + g.perp[0] * t;
    b->pass_q[1] = g.p.y + g.perp[1] * t;
    b->pass_q[2] = g.p.z + g.perp[2] * t;
    b->pass_len = g.len;
    b->new_wp = 1;
}

/* The car has passed its waypoint when the waypoint centre lies behind it along the raw centre step
   (wp_pos to the next wp_pos). */
static int past_plane(const Bot *b) {
    TrackPoint p, q;
    float c0[3], c1[3];
    if (b->wp < 0 || !wp_line(b->wp, &p) || p.next < 0 || !wp_line(p.next, &q)) return 0;
    wp_center(&p, c0);
    wp_center(&q, c1);
    return (c0[0] - b->ref[0]) * (c1[0] - c0[0]) + (c0[2] - b->ref[2]) * (c1[2] - c0[2]) < 0.0f;
}

/* One frame at speed can cross more than one waypoint: step until the waypoint is ahead. The first
   waypoint crossed is the one the aim fraction counts from. During the green its length goes to the
   100 m budget of the start lane. */
static void catch_up(Bot *b) {
    int guard = 0, first = 1;
    while (guard++ < 8 && past_plane(b)) {
        int prev = b->wp;
        if (first) {
            mark_pass(b, prev);
            b->step_w = prev;
            if (b->state == ST_TRACK && b->start_off != 0 && b->start_run < 100.0f) b->start_run += b->pass_len;
            first = 0;
        }
        advance(b);
        if (b->wp == prev) break;
    }
    if (!first) b->pass_w0 = b->wp;
}

/* Nearest waypoint on this branch. Farther than distance^2 3200, take a new one.
   If the car is already past that point's plane, take the next until it is ahead. */
static void reacquire(Bot *b) {
    TrackPoint p;
    float dx, dz;
    int branch, n;
    if (b->wp >= 0 && wp_line(b->wp, &p)) {
        dx = b->ref[0] - p.x;
        dz = b->ref[2] - p.z;
        if (dx * dx + dz * dz <= 3200.0f) {
            catch_up(b);
            return;
        }
    }
    branch = b->state == ST_TRACK ? 0 : b->branch;
    n = nearest_branch(b->ref[0], b->ref[2], branch);
    if (n < 0) return;
    b->wp = n;
    b->new_wp = 1;
    b->step_w = n;
    catch_up(b);
}

/* The car's own latitude as every reader of the game's controller takes it: the waypoint step's (0x5744, step_lat: of
   its point R at the waypoint it last passed, counted from that waypoint's line point, held between waypoints), here in
   the frame of the waypoint p (its centre), as the port's latitudes are counted. Read by the line requests (sub_423890),
   the peloton and the lane's file (sub_42D9D0, sub_430A90), the recovery (sub_4296F0, sub_429A30), the retirement
   (sub_42B5B0, sub_426D90 in state 5) and the human-to-AI prologue (sub_4318C0); the other cars' latitudes are taken from
   their CG (Near, sub_4210F0). Until 19 November 2026 (evening) the port measured it from the car's origin at each call. */
static float car_lat(const Bot *b, const TrackPoint *p) {
    return b->lam_car_e + p->dry;
}

/* The waypoint step's latitude of the car (0x5744, sub_425CC0): of its point R (sub_595520, spec_steer 3.8 bis), the
   nose, at a given waypoint (step_lat). */
static float ref_lat(const Bot *b, const TrackPoint *p) {
    float cx, cz, d;
    cx = p->x - p->px * p->dry;
    cz = p->z - p->pz * p->dry;
    d = p->px * p->px + p->pz * p->pz;
    if (!(d > 1.0e-8f)) return p->dry;
    return ((b->ref[0] - cx) * p->px + (b->ref[2] - cz) * p->pz) / d;
}

static float point_lat(const TrackPoint *p, const float *pos) {
    float cx, cz, d;
    cx = p->x - p->px * p->dry;
    cz = p->z - p->pz * p->dry;
    d = p->px * p->px + p->pz * p->pz;
    if (!(d > 1.0e-8f) || !pos) return p->dry;
    return ((pos[0] - cx) * p->px + (pos[2] - cz) * p->pz) / d;
}

/* Closest of outside, inside, dry, outside+3.5, inside-3.5 (sub_4230B0). The first wins a tie. */
static int nearest_mode(const TrackPoint *p, float lat) {
    static const int order[5] = {9, 7, 8, 10, 6};
    int i, best = 9;
    float bd = 1.0e12f;
    for (i = 0; i < 5; i++) {
        float d = fabsf(lat - line_lat(p, order[i]));
        if (d < bd) {
            bd = d;
            best = order[i];
        }
    }
    return best;
}

static int line_ask(Bot *b, int line, float rate, int forced, float hold);
static int side_timed(const Bot *b, int line);
static int lane_state8(const Bot *b);

/* The line of a racing car on the main loop. One driving line: the dry line. Several (spec_peloton 4.12, spec_erreurs
   3.6): the preferred line, drawn every 360 s among 8, 7, 9 and 10 (rand() % (lines + 1): 0 dry, 1 inside, 2 outside,
   3 or more outside + 3.5), is taken very slowly (0.0005 per tick, held 5 s) when no pass and no draft is running, no
   line change is fading, the side it moves to is clear and the line lock is over; a car heading for the pits takes the
   inside line (0.005, forced, 5 s). After a recovery the car comes back from its edge line the same way. */
static void choose_line(Bot *b, int self, const float *player, float clock) {
    TrackPoint p;
    (void)self;
    (void)player;
    if (b->state != ST_TRACK || b->wp < 0 || !wp_line(b->wp, &p) || p.branch != 0) {
        /* Off the main loop (sub_42D260, its line part): with several driving lines, the state 8 on the pit branch (up to
           the XPITIN line) keeps asking for the inside line 7, and the state 6 on branch 1 (past the XPITOUT line) prefers
           it, applied by the free race's rule; every other state leaves its line as it is: the XPITIN line asks for the
           pitlanepaths line, the XPITOUT line for 9 or 7, the way out of a stall sets its line (exit_line). With one line
           nothing but the dry line is accepted outside the caution, so the line stays 8. Until 21 November 2026 the port
           set the dry line 8 at once on any pit branch and in any other state: at Jacksonville500 (two lines) the cars
           went down the lane on its dry line instead of its inside line. */
        if (g_lines > 1 && b->wp >= 0 && wp_line(b->wp, &p)) {
            if (lane_state8(b) && b->want_pit) {
                line_ask(b, 7, 0.005f, 1, 5.0f);
            } else if (b->state == ST_PIT && b->lane_out && p.branch == 1) {
                b->pref = 7;
                if (clock >= b->line_lock && b->line != b->pref && b->sigma == 0 && b->draft < 0 && b->fade_w <= 0 &&
                    !side_timed(b, b->pref))
                    line_ask(b, b->pref, 0.0005f, 0, 5.0f);
            }
        }
        return;
    }
    if (g_lines <= 1) {
        b->line = 8;
        return;
    }
    if (clock >= b->pref_next && b != &g_bot[PL_ID]) {
        static const int pick[4] = {8, 7, 9, 10};
        int r = game_rand() % (g_lines + 1);
        b->pref = pick[r > 3 ? 3 : r];
        b->pref_next = clock + 360.0f;
    }
    if (b->want_pit) {
        line_ask(b, 7, 0.005f, 1, 5.0f);
        return;
    }
    if (clock < b->line_lock) return;
    if (b->line != b->pref && b->sigma == 0 && b->draft < 0 && b->fade_w <= 0 && !side_timed(b, b->pref))
        line_ask(b, b->pref, 0.0005f, 0, 5.0f);
}

/* Speed picks the waypoint slot (AIAimSpeedsPerWP). The distance to the current
   plane is added, clamped at 2, and one whole step moves the slot forward. */
static void aim_slot(float speed, float geo, int *slot, float *frac) {
    float bin_frac, total, prev, span;
    int n = 0;
    if (!(speed > 0)) speed = 0;
    while (n < 8 && speed >= AV->aim[n]) n++;
    if (n <= 0) {
        span = AV->aim[0] >= 1.0f ? AV->aim[0] : 1.0f;
        bin_frac = speed / span;
    } else {
        prev = AV->aim[n - 1];
        span = n < 8 ? AV->aim[n] - prev : 1.0f;
        if (span < 1.0f) span = 1.0f;
        bin_frac = (speed - prev) / span;
    }
    total = geo + bin_frac;
    if (total > 2.0f) total = 2.0f;
    if (total < 0) total = 0;
    if (total > 1.0f) {
        *slot = n + 1;
        *frac = total - 1.0f;
    } else {
        *slot = n;
        *frac = total;
    }
}

/* The line mode whose latitude the car follows at a waypoint: its mode, on any branch (sub_422EA0 as a landmark: the
   line's latitude of the waypoint, whatever its branch). A car on a pit branch is in mode 8 unless its mode is set
   otherwise: the formation's file line (a rolling start from the pit lane: the file's line of the lane's points, then
   of the track's as the aim crosses onto it), the safety car's 12. Before 16 November (night) the port took the dry line
   on a pit branch and off the track: the file's line came at once when the car left the lane. */
static int line_mode_at(const Bot *b, const TrackPoint *p) {
    (void)p;
    return b->line;
}

/* Start a line change: the latitude fades from the old line to the new one, starting exactly where the
   line latitude is now and never moving away from the new line. Rate per tick of 1/40 s. */
static void line_request(Bot *b, int line, float rate) {
    TrackPoint pc, pw;
    if (line == b->line) return;
    if (b->aim_ok && wp_line(b->aim_wp, &pc)) {
        /* The fade starts on any branch (sub_423890); it starts from the line latitude only when the current and the aimed
           waypoints are on the same branch, else from the old line itself (offset 0). Until 21 November 2026 the port
           faded only with its aim on the main loop: a change asked in the pit lane (XPITOUT's 9 or 7 with several lines)
           moved the line at once. */
        int same = b->wp >= 0 && wp_line(b->wp, &pw) && pw.branch == pc.branch;
        b->fade_old = b->line;
        b->fade_off = same ? b->lam_line - (b->state == ST_TRACK ? b->start_off : 0) - line_lat(&pc, b->line) : 0;
        b->fade_w = 1.0f;
        b->fade_rate = rate;
        b->fade_emin = 100.0f;
    }
    b->line = line;
}

/* A line change asked as the game asks it (sub_423890, spec_peloton 4.12): refused while the last change is held, with
   one driving line for anything but the dry line (except in the caution's modes 21 and 22, while the safety car leads,
   and for the safety car itself); unless forced, refused with one line toward a side where a car is alongside (side
   timers), and with several lines when a car alongside is between the car and the new line. Accepted: a fade at rate per
   tick from the old line, held for hold s (10.5 - 6.5 aggression when 0). */
static int sc_is_on(void);

static int side_timed(const Bot *b, int line) {
    TrackPoint p;
    float tgt, cur;
    if (!b->aim_ok || !wp_line(b->aim_wp, &p)) return 0;
    tgt = line_lat(&p, line);
    cur = line_lat(&p, b->line);
    if (tgt < cur) return g_clock < b->side_lo;
    if (tgt > cur) return g_clock < b->side_hi;
    return 0;
}

static int line_ask(Bot *b, int line, float rate, int forced, float hold) {
    TrackPoint p;
    if (line == b->line) return 1;
    /* The safety car keeps the line its control sets (12, 9 for the lucky dog): its traffic step keeps the lateral
       bounds only (spec_safetycar 3.3.2). */
    if (b == &g_bot[SC_I]) return 0;
    if (g_clock < b->line_until) return 0;
    if (g_lines <= 1 && line != 8 && b->yel != 21 && b->yel != 22 && !sc_is_on() && b != &g_bot[SC_I]) return 0;
    if (!forced) {
        if (g_lines <= 1) {
            if (side_timed(b, line)) return 0;
        } else if ((b->aim_ok && wp_line(b->aim_wp, &p)) || (b->wp >= 0 && wp_line(b->wp, &p))) {
            /* The new line's latitude at the aimed waypoint (sub_422EA0's default, the last tick's aim) less the car's
               (the step's, 0x5744; sub_423890). */
            float dl = line_lat(&p, line) - car_lat(b, &p);
            int k;
            /* A car alongside (|d| under my length) on that side, nearer than the move: each of the five slots' last
               measure, whatever the slot holds now (sub_423890). */
            for (k = 0; k < 5; k++) {
                if (fabsf(b->sl_d[k]) < veh_of(b)->len && b->sl_y[k] * dl > 0 && fabsf(b->sl_y[k]) < fabsf(dl)) return 0;
            }
        }
    }
    line_request(b, line, rate);
    b->line_until = g_clock + (hold > 0 ? hold : 10.5f - 6.5f * b->aggr);
    return 1;
}

/* Line latitude at the aimed waypoint: the mode's latitude (blended during a line change), the start
   lane, the slow wander outside qualifying, held to the road of that waypoint. A recovery or a retirement
   aims at its own latitude instead. */
/* The car's line at a waypoint as it drives it now (sub_424450): its line with the start-lane offset, blended with the
   line it is leaving by the fade's weight. Nothing moves (line_target steps the fade). */
/* ---------- Autocalibrate AI Mode (spec_petits_systemes 2) ----------
   The AIW's learned offsets, one lateral (m) and one speed (m/s) offset per waypoint (the base's +8 and +0xC of each
   point), zero at each AIW read (sub_431CC0) and kept from session to session while it stays loaded; the learning flag
   of the base (byte_74B4B8), dropped only by a successful end or a new AIW. g_no_player: a session without the local
   player's car (the kiosk, byte_73476D = 0), which the field's count reads. */
static float *g_lrn_lat, *g_lrn_spd;
static int g_lrn_n;
static unsigned g_lrn_serial;
static char g_lrn_written[PATH_CAP + 136]; /* the last file written (test log) */
static char g_lrn_read_last[PATH_CAP];     /* the last file read, and the files read since ai_learn_read_take */
static int g_lrn_read_n;

int ai_learn_read_take(char *path, size_t cap) {
    int n = g_lrn_read_n;
    str_copy(path, cap, g_lrn_read_last);
    g_lrn_read_n = 0;
    return n;
}
static int g_learning;
static void (*g_learn_hook)(int what, float value);

void ai_set_learn_hook(void (*learn)(int what, float value)) {
    g_learn_hook = learn;
}

void ai_set_no_player(int on) {
    g_no_player = on != 0;
}

int ai_learning(void) {
    return g_learning;
}

static void lrn_room(void) {
    int n = track_line_count();
    unsigned serial = track_lines_serial();
    if (g_lrn_lat && g_lrn_n == n && g_lrn_serial == serial) return;
    free(g_lrn_lat);
    free(g_lrn_spd);
    g_lrn_lat = g_lrn_spd = 0;
    g_lrn_n = 0;
    g_lrn_serial = serial;
    g_learning = 0;
    if (n <= 0) return;
    g_lrn_lat = xmalloc(sizeof(float) * (size_t)n);
    g_lrn_spd = xmalloc(sizeof(float) * (size_t)n);
    memset(g_lrn_lat, 0, sizeof(float) * (size_t)n);
    memset(g_lrn_spd, 0, sizeof(float) * (size_t)n);
    g_lrn_n = n;
}

/* The vehicles of the session (the game's Value): the player's car, then the field's cars present. */
static int field_vehicles(void) {
    int i, n = g_no_player ? 0 : 1;
    for (i = 0; i < g_count; i++) n += !g_bot[i].booted;
    return n;
}

/* The learned (while learning) or loaded (its <scene>.ini) offsets of waypoint w for a car on the dry line (mode 8),
   on the main path only (sub_421FF0 at 0x422400, sub_429D50 at 0x42A850 and 0x42AD20). */
static float lrn_lat_at(const Bot *b, int w, const TrackPoint *p) {
    if (b->line != 8 || p->branch != 0 || w < 0) return 0;
    if (g_learning) return w < g_lrn_n ? g_lrn_lat[w] : 0;
    return w < b->lt_n && b->lt_lat ? b->lt_lat[w] : 0;
}

/* The speed offset: walk_lrn_spd_at, from the braking walk's inputs. */

/* The file's name: the scene's (its GDB's file name without folder and extension) and ".ini". */
static void lrn_file_name(char *out, size_t cap) {
    const char *g = phys_track_gdb(), *s = strrchr(g, '/'), *b = strrchr(g, '\\'), *dot;
    if (b && (!s || b > s)) s = b;
    str_copy(out, cap, s ? s + 1 : g);
    dot = strrchr(out, '.');
    if (dot) out[dot - out] = 0;
    if (strlen(out) + 5 < cap) strcat(out, ".ini");
}

/* Port: the folder of the port's copy of a vehicle folder, under its own UserData (LearnedAI, then the folder's path
   below VehiclesDir); 0 for a folder outside VehiclesDir. */
static int lrn_mirror(const char *dir, char *out, size_t cap) {
    const char *vabs = vref_vehicles_dir();
    size_t n = strlen(vabs);
    while (n > 1 && (vabs[n - 1] == '/' || vabs[n - 1] == '\\')) n--;
    if (!n || strlen(dir) < n || strncasecmp(dir, vabs, n) != 0 || (dir[n] && dir[n] != '/' && dir[n] != '\\')) return 0;
    snprintf(out, cap, "%s/UserData/LearnedAI%s", plat_own_root(apps_root()), dir + n);
    return 1;
}

/* Its file, as the game looks for it (sub_430000 -> sub_476440): from the VEH's folder up to VehiclesDir; the port's
   copy of each folder (lrn_mirror) first, the game's folder then. */
static int lrn_find(const char *veh_file, char *out, size_t cap) {
    char name[128], dir[PATH_CAP], mir[PATH_CAP];
    size_t floor = strlen(vref_vehicles_dir());
    int i;
    if (!veh_file[0]) return 0;
    lrn_file_name(name, sizeof(name));
    parent_of(veh_file, dir, sizeof(dir));
    for (i = 0; i < 32 && dir[0]; i++) {
        if (lrn_mirror(dir, mir, sizeof(mir)) && find_ci(mir, name, out, cap)) return 1;
        if (strlen(dir) <= floor) break;
        parent_of(dir, dir, sizeof(dir));
    }
    parent_of(veh_file, dir, sizeof(dir));
    return veh_ref_find(dir, vref_vehicles_dir(), name, ".ini", out, cap);
}

/* The tables of a car's file (sub_424F90): "size=n" makes two tables of n zeros, each "lat=(i,a,b)" with 0 <= i < n
   fills them. */
static void lrn_read(Bot *b) {
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    const char *p;
    free(b->lt_lat);
    free(b->lt_spd);
    b->lt_lat = b->lt_spd = 0;
    b->lt_n = 0;
    if (!lrn_find(b->veh_file, path, sizeof(path)) || !read_file(path, &data, &size) || !data) {
        free(data);
        return;
    }
    g_lrn_read_n++;
    str_copy(g_lrn_read_last, sizeof(g_lrn_read_last), path);
    for (p = (const char *)data; p && *p;) {
        const char *e = strchr(p, '\n');
        char line[160];
        size_t n = e ? (size_t)(e - p) : strlen(p);
        float f[3];
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        if (strncasecmp(line, "size=", 5) == 0) {
            int k = atoi(line + 5);
            free(b->lt_lat);
            free(b->lt_spd);
            b->lt_lat = b->lt_spd = 0;
            b->lt_n = 0;
            if (k > 0 && k < 1000000) {
                b->lt_lat = xmalloc(sizeof(float) * (size_t)k);
                b->lt_spd = xmalloc(sizeof(float) * (size_t)k);
                memset(b->lt_lat, 0, sizeof(float) * (size_t)k);
                memset(b->lt_spd, 0, sizeof(float) * (size_t)k);
                b->lt_n = k;
            }
        } else if (strncasecmp(line, "lat=", 4) == 0) {
            const char *q = strchr(line, '(');
            if (q && floats_in(q + 1, f, 3) == 3) {
                int i = file_ftoi(f[0]);
                if (i >= 0 && i < b->lt_n) {
                    b->lt_lat[i] = f[1];
                    b->lt_spd[i] = f[2];
                }
            }
        }
        p = e ? e + 1 : 0;
    }
    free(data);
}

/* The file of the learning car (sub_41BF90), with two vehicles only: the port writes it in its own UserData
   (lrn_mirror of the VEH's folder), never in the game's folders. */
static void lrn_write(const Bot *b) {
    char dir[PATH_CAP], mir[PATH_CAP], name[128], path[PATH_CAP + 136];
    char *text;
    size_t cap, len = 0;
    int i;
    if (field_vehicles() != 2 || !b->veh_file[0] || !g_lrn_lat) return;
    parent_of(b->veh_file, dir, sizeof(dir));
    if (!lrn_mirror(dir, mir, sizeof(mir))) return;
    lrn_file_name(name, sizeof(name));
    make_dirs(mir);
    snprintf(path, sizeof(path), "%s/%s", mir, name);
    cap = 32 + (size_t)g_lrn_n * 48;
    text = xmalloc(cap);
    len += (size_t)snprintf(text + len, cap - len, "size=%d\r\n", g_lrn_n);
    for (i = 0; i < g_lrn_n && len < cap; i++)
        len += (size_t)snprintf(text + len, cap - len, "lat=(%d,%.3f,%.3f)\r\n", i, (double)g_lrn_lat[i], (double)g_lrn_spd[i]);
    if (len + 3 < cap) len += (size_t)snprintf(text + len, cap - len, "\r\n");
    if (write_file(path, text, len)) str_copy(g_lrn_written, sizeof(g_lrn_written), path);
    free(text);
}

const char *ai_learn_file(void) {
    return g_lrn_written;
}

/* The learning's cost (port tool, the "learn:" line of each lap): steps and their time since the last lap. */
static unsigned g_lrn_steps;
static uint64_t g_lrn_us;

void ai_learn_stats(unsigned *steps, double *us_each, float *tol, float *err) {
    int i;
    *steps = g_lrn_steps;
    *us_each = g_lrn_steps ? (double)g_lrn_us / (double)g_lrn_steps : 0;
    *tol = *err = 0;
    for (i = 0; i < g_count; i++) {
        if (g_bot[i].slot == 1) {
            *tol = g_bot[i].lr_tol;
            *err = g_bot[i].lr_err;
        }
    }
}

static void lrn_say(int what, float value) {
    if (g_learn_hook) g_learn_hook(what, value);
}

/* Three points' learned values moved toward their mean: 0.75 of their own plus a quarter of the mean (the sum in the
   game's order, a + b + c). */
static void lrn_smooth(float *v, int a, int b, int c, int cap15) {
    float m = (v[a] + v[b] + v[c]) * 0.33333334f * 0.25f;
    v[a] = v[a] * 0.75f + m;
    v[b] = v[b] * 0.75f + m;
    v[c] = v[c] * 0.75f + m;
    if (cap15) {
        if (v[a] > 15.0f) v[a] = 15.0f;
        if (v[b] > 15.0f) v[b] = 15.0f;
        if (v[c] > 15.0f) v[c] = 15.0f;
    }
}

/* One learning step at waypoint w (sub_424860): lat the car's latitude from the line there, first 0 in the step's call
   on the point before. The order of each write is the game's (spec_petits_systemes 2, the step's six points). */
static void lrn_step(Bot *b, int w, float lat, int first, int depth) {
    TrackPoint p;
    float lp, a, u[4], f, q = 1.0f, alp;
    double c = b->lr_bend;
    int armed, n, pp, pn;
    if (w < 0 || w >= g_lrn_n || !wp_line(w, &p) || p.prev < 0 || p.next < 0 || p.prev >= g_lrn_n || p.next >= g_lrn_n) return;
    pp = p.prev;
    pn = p.next;
    lp = first ? lat - b->lr_prev + lat : lat;
    phys_wheel_use(u);
    a = (u[0] + u[1]) * 0.5f;
    /* 2. Armed: not when the bend changed side (h dropped when the car is more than 0.5 m off); the bend's side. */
    if (b->lr_side != 0 && (b->lr_side >= 0 || c >= 0.015f) && (b->lr_side <= 0 || c <= -0.015f)) {
        if (fabsf(lp) > 0.5f) b->lr_armed = 0;
        armed = 0;
    } else {
        armed = b->lr_armed != 0;
    }
    if (c < -0.015f) b->lr_side = -1;
    if (c > 0.015f) b->lr_side = 1;
    /* 3. The lap's error and the run of points off the line. */
    if (fabsf(lat) <= 0.5f) {
        b->lr_run = 0;
    } else {
        b->lr_run++;
        b->lr_due = 3.4028235e38f;
        b->lr_err += fabsf(lat) - 0.5f;
    }
    n = b->lr_run < 10 ? b->lr_run : 10;
    f = 1.0f - (float)n * 0.1f;
    alp = fabsf(lp);
    if (alp <= 0.15000001f && first) {
        /* 4. On the line: more speed at the point before in a bend left with grip to spare; armed after 1 s. */
        if (a < 0.80000001f && ((c < 0 && lat < 0.1f) || (c > 0 && lat > -0.1f))) g_lrn_spd[pp] += 0.25f * (0.80000001f - a);
        if (g_clock <= b->lr_due) {
            if (b->lr_due == 3.4028235e38f) b->lr_due = g_clock + 1.0f;
        } else {
            b->lr_armed = 1;
            b->lr_side = 0;
            b->lr_due = 3.4028235e38f;
        }
    } else if (armed) {
        if (a > 1.0f) {
            /* 5. The front tyres past their limit: less speed here, and where the offsets end behind. */
            if (g_lrn_spd[w] > 0) g_lrn_spd[w] = 0;
            if (g_lrn_spd[w] < -4.0f || fabsf(g_lrn_lat[w]) > 1.0f) {
                TrackPoint qp;
                int qw = w, k = 0;
                float d = a - 1.0f > 1.0f ? 1.0f : a - 1.0f;
                q = 0.3f;
                while (fabsf(g_lrn_lat[qw]) > 0.1f) {
                    if (++k > 50 || !wp_line(qw, &qp) || qp.prev < 0 || qp.prev >= g_lrn_n) break;
                    qw = qp.prev;
                }
                if (wp_line(qw, &qp) && qp.prev >= 0 && qp.next >= 0 && qp.prev < g_lrn_n && qp.next < g_lrn_n) {
                    g_lrn_spd[qw] -= d;
                    lrn_smooth(g_lrn_spd, qp.prev, qw, qp.next, 0);
                }
            }
            if ((c < 0 && lat > 0) || (c > 0 && lat < 0)) g_lrn_spd[w] -= (a - 1.0f) * q * f;
        } else if (first && a < 0.80000001f && ((c < 0 && lat < 0) || (c > 0 && lat > 0))) {
            g_lrn_spd[pp] += (0.80000001f - a) * 0.25f;
        }
        if (fabsf(b->lr_prev) < alp || !first) {
            /* The lateral correction, the offset beyond 6 m moved to the point before. */
            float *d = g_lrn_lat, x;
            int deep = lp <= 0 ? d[w] > 6.0f : d[w] < -6.0f;
            if ((lp <= 0 && d[w] < 0) || (lp > 0 && d[w] > 0)) f *= 2.0f;
            x = lp * f;
            if (deep) {
                if (depth < g_lrn_n) lrn_step(b, pp, lp, 0, depth + 1);
            } else if (lp <= 0 ? d[w] > 4.0f : d[w] < -4.0f) {
                d[w] -= 0.1f * x > q ? q : 0.1f * x;
                d[pp] -= 0.15000001f * x > q ? q : 0.15000001f * x;
            } else if (lp <= 0 ? d[w] > 2.0f : d[w] < -2.0f) {
                d[w] -= 0.1f * x > q ? q : 0.1f * x;
                d[pp] -= 0.1f * x > q ? q : 0.1f * x;
            } else {
                d[w] -= 0.2f * x > q ? q : 0.2f * x;
            }
        }
    }
    if (first) b->lr_prev = lat;
    /* 6. The three points smoothed (lateral: before, after, here; speed: after, before, here), the speed offsets held
       to 15 m/s. */
    lrn_smooth(g_lrn_lat, pp, pn, w, 0);
    lrn_smooth(g_lrn_spd, pn, pp, w, 1);
}

/* The learning car's lap (sub_4316E0, 2 s after its line): better than the tolerance ends the learning (the file
   written), else the tolerance opens 2 cm. */
static void lrn_lap(Bot *b) {
    if (!g_learning || b->slot != 1 || field_vehicles() != 2) return;
    /* (test log) the lap's error, the tolerance and the steps' cost, before the game's test */
    lrn_say(8, 0);
    g_lrn_steps = 0;
    g_lrn_us = 0;
    if (b->lr_err >= b->lr_tol) {
        lrn_say(2, b->lr_err);
        b->lr_tol += 0.02f;
        b->lr_err = 0;
    } else {
        lrn_say(3, 0);
        lrn_write(b);
        g_learning = 0;
        lrn_say(7, 0);
        lrn_say(4, b->lr_err);
    }
}

/* The chat's line to the cars the AI drives (sub_4BD200 -> sub_423430), while learning: "status" and "finish", then
   the game's draws of a reply that goes nowhere. */
static int name_at(const char *line, const char *name) {
    size_t n = strlen(name);
    return strncasecmp(line, name, n) == 0;
}

static int name_in(const char *line, const char *name) {
    size_t n = strlen(name), i;
    if (!n) return 1;
    for (i = 0; line[i]; i++)
        if (strncasecmp(line + i, name, n) == 0) return 1;
    return 0;
}

void ai_chat(const char *line) {
    int i, value = field_vehicles();
    if (!g_learning) return;
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        if (b->booted || name_at(line, b->name)) continue;
        if (name_in(line, "status")) {
            lrn_say(5, b->lr_tol);
        } else if (name_in(line, "finish")) {
            b->lr_tol = 10000000.0f;
            lrn_say(6, 0);
        }
        if (name_in(line, b->name)) continue;
        if (game_rand() % (b->chat_k + 20) == 0 && value > 0 && game_rand() % value == 0) {
            b->chat_k += 20;
            if (!strchr(line, '!') && !strchr(line, '?')) (void)(game_rand() % 4);
        }
    }
}

/* The test day's start of the learning (sub_430FC0, the car's first tick in its phase 5): the key, two vehicles,
   the field's first car; its garage left at once (sub_427C50). */
static void lrn_begin(Bot *b) {
    b->lr_seen = 1;
    if (g_race.kind != 0 || settings_value("Autocalibrate AI Mode", 0) == 0 || field_vehicles() != 2 || b->slot != 1) return;
    b->lr_tol = 0;
    lrn_say(1, 0);
    g_learning = 1;
    b->lr_go = 1;
}

static float line_at_wp(const Bot *b, const TrackPoint *p) {
    float l = line_lat(p, line_mode_at(b, p)) + b->start_off;
    if (b->fade_w > 0) l = l * (1.0f - b->fade_w) + (line_lat(p, b->fade_old) + b->fade_off) * b->fade_w;
    return l;
}

static float line_target(Bot *b, int wc) {
    WpG g;
    float lam, lnew;
    if (b->rec != REC_NONE || b->retired == 1) return b->rec_lat;
    if (!wp_geom(wc, &g)) return b->lat;
    lnew = line_lat(&g.p, line_mode_at(b, &g.p));
    lam = lnew;
    if (b->fade_w > 0) {
        float lold = line_lat(&g.p, b->fade_old) + b->fade_off, e, span = fabsf(lold - lnew);
        b->fade_w -= b->fade_rate;
        if (b->fade_w < 0) b->fade_w = 0;
        lam = lnew + (lold - lnew) * b->fade_w;
        e = fabsf(lam - lnew);
        if (e > b->fade_emin) {
            if (span >= 0.1f) {
                b->fade_w = b->fade_emin / span;
                lam = lnew + (lold - lnew) * b->fade_w;
                e = b->fade_emin;
            } else {
                b->fade_w = 0;
                lam = lnew;
                e = 0;
            }
        }
        if (e < b->fade_emin) b->fade_emin = e;
    }
    /* The learned offset of the aimed point (Autocalibrate AI Mode) is not part of this latitude: the lateral law adds it
       after its offset's step, past the road band (aim_steer, sub_421FF0 at 0x422435). */
    if (b->state == ST_TRACK) lam += b->start_off;
    /* The wander: none in qualifying, none while learning (0x423030). */
    if (b->state == ST_TRACK && !g_race.qualifying && !g_learning && b->wob_per > 0)
        lam += b->wob_amp * sim_sinf(g_clock / b->wob_per) * b->wob_rho;
    if (lam < g.road_lo) lam = g.road_lo;
    if (lam > g.road_hi) lam = g.road_hi;
    return lam;
}

/* Horizontal angle between a waypoint's line direction and the chord to the line point six waypoints on,
   at least 0.02411 rad. */
static float chord_angle6(const Bot *b, int w0) {
    WpG a;
    TrackPoint q;
    float cx, cz, cl, dl, c;
    int k, cur = w0;
    if (!wp_geom(w0, &a) || !(a.len > 0)) return 0.02411f;
    q = a.p;
    for (k = 0; k < 6; k++) {
        int nx = follow_next(b, &q, cur);
        if (nx < 0 || !wp_line(nx, &q)) return 0.02411f;
        cur = nx;
    }
    cx = q.x - a.p.x;
    cz = q.z - a.p.z;
    cl = sqrtf(cx * cx + cz * cz);
    dl = sqrtf(a.dir[0] * a.dir[0] + a.dir[2] * a.dir[2]);
    if (!(cl > 1.0e-3f) || !(dl > 1.0e-3f)) return 0.02411f;
    c = (cx * a.dir[0] + cz * a.dir[2]) / (cl * dl);
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    c = sim_acosf(c);
    return c > 0.02411f ? c : 0.02411f;
}

/* Latitude (centre frame of waypoint g) where the horizontal line from the car's point R along (hx, hz) crosses
   the waypoint's perpendicular through its line point. */
static float ray_lat(const Bot *b, const WpG *g, float hx, float hz) {
    float px = g->perp[0], pz = g->perp[2], pl = sqrtf(px * px + pz * pz), den, num;
    if (!(pl > 1.0e-4f)) return g->p.dry;
    px /= pl;
    pz /= pl;
    den = px * hz - pz * hx;
    num = (b->ref[0] - g->p.x) * hz - (b->ref[2] - g->p.z) * hx;
    if (fabsf(den) < 1.0e-3f) return g->p.dry + (num * den >= 0 ? 50.0f : -50.0f);
    return g->p.dry + num / den;
}

/* Reachable range on a new waypoint (or once the aim has left it): where the headings yaw +- 1.2 k cross
   the aimed waypoint's perpendicular, k = min(chord angle / max(v / reference speed, 0.1), 1.3), widened
   to 2 m around the velocity line. */
static void reach_range(Bot *b, int w0, int wc) {
    AiVeh *const AV = veh_sel(b);
    WpG gc, g0;
    float pace = b->pace_now > 0 ? b->pace_now : 1.0f, prof, r, k, half, l1, l2, tv, fx, fz;
    if (!wp_geom(wc, &gc) || !wp_geom(w0, &g0)) return;
    /* The reference speed (sub_425CC0): the car's table speed at the point's turning radius (sub_59A3B0, the third
       pass's radius, spec_ai_physics 13) times the pace, 70 at most. Until 16 November 2026 (evening) the speed
       profile's (which also holds the braking ahead). */
    (void)AV;
    prof = (g_rad && w0 >= 0 && w0 < g_geo_n) ? table_speed(g_rad[w0] > 0 ? 1.0f / g_rad[w0] : 1.0e6f) * pace : 70.0f;
    if (prof > 70.0f) prof = 70.0f;
    if (prof < 1.0f) prof = 1.0f;
    r = b->speed / prof;
    k = chord_angle6(b, w0) / (r > 0.1f ? r : 0.1f);
    if (k > 1.3f) k = 1.3f;
    half = 1.2f * k;
    l1 = ray_lat(b, &gc, -sim_sinf(b->yaw + half), -sim_cosf(b->yaw + half));
    l2 = ray_lat(b, &gc, -sim_sinf(b->yaw - half), -sim_cosf(b->yaw - half));
    b->r_lo = l1 < l2 ? l1 : l2;
    b->r_hi = l1 < l2 ? l2 : l1;
    /* The velocity line: on the main line and on the track, through the plane of the waypoint normal and
       the velocity; elsewhere the horizontal velocity (the nose under 1 m/s). */
    {
        float nv[3], den;
        nv[0] = g0.p.ny * b->vel[2] - g0.p.nz * b->vel[1];
        nv[1] = g0.p.nz * b->vel[0] - g0.p.nx * b->vel[2];
        nv[2] = g0.p.nx * b->vel[1] - g0.p.ny * b->vel[0];
        den = nv[0] * gc.perp[0] + nv[1] * gc.perp[1] + nv[2] * gc.perp[2];
        if (gc.p.branch == 0 && b->on_track && den > 0.1f) {
            tv = gc.p.dry + ((b->ref[0] - gc.p.x) * nv[0] + (b->ref[1] - gc.p.y) * nv[1] + (b->ref[2] - gc.p.z) * nv[2]) / den;
        } else {
            float vh = sqrtf(b->vel[0] * b->vel[0] + b->vel[2] * b->vel[2]);
            if (vh >= 1.0f) {
                fx = b->vel[0] / vh;
                fz = b->vel[2] / vh;
            } else {
                heading_fwd(b->yaw, &fx, &fz);
            }
            tv = (fabsf(fx) > 1.0e-6f || fabsf(fz) > 1.0e-6f) ? ray_lat(b, &gc, fx, fz) : gc.p.dry;
        }
    }
    b->t_vel = tv;
    if (b->r_lo <= tv - 2.0f) {
        if (b->r_hi < tv + 2.0f) b->r_hi = tv + 2.0f;
    } else {
        b->r_lo = tv - 2.0f;
    }
    b->range_dirty = 0;
}

/* The share of the half road free on each side (sub_422D90, called by the waypoint step sub_425CC0 at each of its
   steps, before the new waypoint's window and the car's latitude are taken: it reads the edges of the last window, the
   latitude of the last measure and the line fade as the last tick left them): from the car's latitude to the window's
   road edge on that side, over half the road between the two edges, at most 1, at least the last step's less 0.05, at
   least 0; both 1 while a line change fades in (+0x5AA4). The pack's side-by-side bounds and the overtaking's abandon
   read it. Until 23 November 2026 (evening) the port took it after the new window and latitude, a step early. */
static void rho_step(Bot *b) {
    b->rho_tick = g_tick_n;
    if (b->fade_w > 0) {
        b->rho_hi = b->rho_lo = 1.0f;
    } else {
        float h = 0.5f * (b->edge_hi - b->edge_lo), lo = b->lam_car_e - b->edge_lo, hi = b->edge_hi - b->lam_car_e;
        float plo = b->rho_lo - 0.05f, phi = b->rho_hi - 0.05f;
        b->rho_lo = lo < h ? (lo < 0 ? 0 : lo) / h : 1.0f;
        b->rho_hi = hi < h ? (hi < 0 ? 0 : hi) / h : 1.0f;
        if (phi > b->rho_hi) b->rho_hi = phi;
        if (plo > b->rho_lo) b->rho_lo = plo;
        if (b->rho_hi < 0) b->rho_hi = 0;
        if (b->rho_lo < 0) b->rho_lo = 0;
    }
}

/* The waypoint step's part that every reader of the car's place takes from (sub_425CC0, for every car before every
   controller): on a waypoint set by a placement or a branch change, the passage counted from the line of the waypoint
   before; then the car's latitude (0x5744) and the flag "on the track" (0x5978). Run for every car before the
   controllers (step_marks) and again, without effect, at the head of aim_prepare (a waypoint set since). */
static void step_lat(Bot *b) {
    WpG g0;
    if (b->wp < 0 || !wp_geom(b->wp, &g0)) return;
    if (b->pass_w0 != b->wp) {
        /* Set by a placement or a branch change: count from the line of the waypoint before. */
        if (g0.p.prev >= 0) {
            mark_pass(b, g0.p.prev);
        } else {
            memcpy(b->pass_q, b->ref, sizeof(b->pass_q));
            b->pass_len = g0.len;
        }
        b->pass_w0 = b->wp;
        b->new_wp = 1;
        b->step_w = b->wp;
    }
    /* The car's latitude (0x5744) and the flag "on the track" (0x5978), only on a new waypoint or once the aim has left
       the reachable range (sub_425CC0; spec_steer 3.8 bis): the latitude from the line point of the waypoint the step
       started from (the one just passed), the flag with the new waypoint's road widths + 1 m. Between, both hold. Until
       19 November 2026 the port measured both at every tick on the current waypoint. */
    if (b->new_wp || b->range_dirty) {
        TrackPoint ps;
        if (!(b->step_w >= 0 && wp_line(b->step_w, &ps))) ps = g0.p;
        b->lam_car_e = ref_lat(b, &ps) - ps.dry;
        b->on_track = (g0.p.width_l > 0.5f && g0.p.width_r > 0.5f)
                          ? (b->lam_car_e + g0.p.dry > -(g0.p.width_l + 1.0f) && b->lam_car_e + g0.p.dry < g0.p.width_r + 1.0f)
                          : 1;
    }
    b->lam_car = b->lam_car_e + g0.p.dry;
}

/* Before the bounds: the aim slot and waypoint (AIAimSpeedsPerWP plus the distance from the waypoint just
   passed over that waypoint's segment), the line latitude there, where the car is across the road, and on
   a new waypoint the road edges of the window and the reachable range. */
static void aim_prepare(Bot *b) {
    WpG g0;
    TrackPoint t;
    float dq[3], geo;
    int cur, k, slot;
    b->aim_ok = 0;
    if (b->wp < 0 || !wp_geom(b->wp, &g0)) return;
    step_lat(b);
    /* Autocalibrate AI Mode: the learning car's step at each new waypoint of the main path (sub_425CC0 at 0x426799),
       from its latitude off the line there. */
    if (b->new_wp && g_learning && b->slot == 1 && g0.p.branch == 0) {
        uint64_t t0 = prof_now();
        lrn_step(b, b->wp, b->lam_car - g0.p.dry, 1, 0);
        g_lrn_us += prof_now() - t0;
        g_lrn_steps++;
    }
    if (b->new_wp) {
        /* Road edges over W0..W(2n), n the last slot, counted from each line point. */
        float elo = -100.0f, ehi = 100.0f, flo = -100.0f, fhi = 100.0f;
        int n2 = 2 * b->aim_slot, ref = g0.p.branch;
        WpG gi = g0;
        /* The obstacle mark ends when the car reaches its waypoint (sub_425CC0). */
        if (b->ob_at == b->wp + 1) {
            b->ob_at = 0;
            b->ob_lo = 1.0f;
            b->ob_hi = -1.0f;
        }
        /* Only the waypoints on the branch of Wn count (+/-100 m without one; sub_425CC0). */
        {
            TrackPoint q = g0.p;
            cur = b->wp;
            for (k = 0; k < b->aim_slot; k++) {
                int nx = follow_next(b, &q, cur);
                if (nx < 0 || !wp_line(nx, &q)) break;
                cur = nx;
                ref = q.branch;
            }
        }
        cur = b->wp;
        for (k = 0; k <= n2; k++) {
            if (gi.p.branch == ref) {
                if (gi.road_hi - gi.p.dry < ehi) ehi = gi.road_hi - gi.p.dry;
                if (gi.road_lo - gi.p.dry > elo) elo = gi.road_lo - gi.p.dry;
                if (gi.far_hi - gi.p.dry < fhi) fhi = gi.far_hi - gi.p.dry;
                if (gi.far_lo - gi.p.dry > flo) flo = gi.far_lo - gi.p.dry;
            }
            {
                int nx = follow_next(b, &gi.p, cur);
                if (nx < 0 || !wp_geom(nx, &gi)) break;
                cur = nx;
            }
        }
        /* While a car is alongside on a side, that side's edges 3.5 m in, as they are counted here. The far band is the
           band of the modes that keep only the reachable range (aim_bounds). */
        if (g_clock < b->side_lo) {
            elo += 3.5f;
            flo += 3.5f;
        }
        if (g_clock < b->side_hi) {
            ehi -= 3.5f;
            fhi -= 3.5f;
        }
        b->edge_lo = elo;
        b->edge_hi = ehi;
        b->wfar_lo = flo;
        b->wfar_hi = fhi;
    }
    /* A car the waypoint step did not take this tick (released from its grid slot in this tick's controller): its share
       of the free road from the edges just taken. */
    if (b->rho_tick != g_tick_n) rho_step(b);
    dq[0] = b->ref[0] - b->pass_q[0];
    dq[1] = b->ref[1] - b->pass_q[1];
    dq[2] = b->ref[2] - b->pass_q[2];
    geo = b->pass_len > 0.05f ? sqrtf(dq[0] * dq[0] + dq[1] * dq[1] + dq[2] * dq[2]) / b->pass_len : 0;
    aim_slot(b->form == 25 ? 0.5f * b->speed : b->speed, geo, &slot, &b->aim_frac);
    if (b->stall_aim0) slot = 0;
    cur = b->wp;
    t = g0.p;
    for (k = 0; k < slot; k++) {
        int nx = follow_next(b, &t, cur);
        if (nx < 0 || !wp_line(nx, &t)) break;
        cur = nx;
    }
    b->aim_wp = cur;
    b->aim_slot = slot;
    b->lam_line = line_target(b, cur);
    b->lam_line_e = wp_line(cur, &t) ? b->lam_line - t.dry : b->lam_line;
    if (b->new_wp || b->range_dirty) reach_range(b, b->wp, cur);
    /* The state machine's range (sub_42C020, at every tick, after the step's and before the bounds and the aimed
       latitude read it): in the lane (state 9) the line point of the aimed waypoint +- 100 m; on the straight out of
       the garage (state 11) +- 2 m; rejoining the lane after the stall (state 19) the current waypoint's road edges
       less 1.5 m, counted from its line point (+0x90, +0x94). The aimed latitude then seldom leaves it, so the car's
       latitude and its flag "on the track" are measured again only at a new waypoint: out of its garage the car keeps
       the off-road throttle cap of 0.8 for the whole straight, as in the real game's recording 015. Until 20 November
       2026 the port kept the step's range there (the flag measured again at every tick, the cap gone after 0.9 m at
       Montreal). The stall's way out (state 10) keeps the port's own forced latitude. The states 8 (on the pit branch,
       before the XPITIN line) and 6 (past the XPITOUT line, still on the branch) keep the step's range, as on the track.
       Until 21 November 2026 the port gave them the lane's +- 100 m. */
    if (b->state == ST_PIT && b->exit_phase != 10 && !b->lane_out && !lane_state8(b)) {
        float dc = wp_line(cur, &t) ? t.dry : 0;
        if (b->leaving) {
            b->r_lo = dc - 2.0f;
            b->r_hi = dc + 2.0f;
        } else if (b->exit_phase == 19) {
            float lo, hi;
            road_band(&g0.p, &lo, &hi);
            b->r_lo = lo - g0.p.dry + dc;
            b->r_hi = hi - g0.p.dry + dc;
        } else {
            b->r_lo = dc - 100.0f;
            b->r_hi = dc + 100.0f;
        }
    }
    b->new_wp = 0;
    b->aim_ok = 1;
}

/* Start of the tick's bounds: the reachable range +- 2 m, then the far band of the waypoints within
   0.5 v + 10 m and the road band within 1.5 v + 20 m (at most 2n + 5 waypoints from W0), each relative
   to its own line and re-centred on the aimed waypoint's line. The far band applies on the aim's branch;
   the road band once the car is within 2 m of the road (the edge pulled in 3.5 m on a side with a car
   alongside). Both narrow through the bound primitives, so the bounds never cross. */
static int lower_hi(Bot *b, float x);
static int raise_lo(Bot *b, float x);

static void aim_bounds(Bot *b) {
    WpG g0, gi;
    float c0[3], d0, vl, nearw, farw, s, ap, am, bp, bm, lc, lv, dc;
    int k, kmax, cur, same;
    b->lo_b = b->r_lo - 2.0f;
    b->hi_b = b->r_hi + 2.0f;
    b->rmin = b->bmin = -1.0e6f;
    b->rmax = b->bmax = 1.0e6f;
    b->band_lo_e = -1.0e6f;
    b->band_hi_e = 1.0e6f;
    if (b->form == 17 || b->form == 25 || b->yel == 21 || b->yel == 22) {
        /* Rolling formation, approach of the slot, caution queue (sub_427F30 stops here in these modes): the reachable
           range +/- 2 m alone, the road band 10 m beyond it (12 m below, counted from the bound), the far band the one
           of the last pass over the window (sub_425CC0) or of the last tick that measured its own. */
        TrackPoint pc;
        float dc = 0;
        b->bmin = b->lo_b - 10.0f;
        b->bmax = b->r_hi + 10.0f;
        if (b->aim_ok && wp_line(b->aim_wp, &pc)) {
            b->rmin = b->wfar_lo + pc.dry;
            b->rmax = b->wfar_hi + pc.dry;
            dc = pc.dry;
        }
        b->band_lo_e = b->bmin - dc;
        b->band_hi_e = b->bmax - dc;
        return;
    }
    if (!b->aim_ok || !wp_geom(b->wp, &g0)) return;
    wp_center(&g0.p, c0);
    /* The CG's (sub_427F30 reads the body's own point, in 3D; until 19 November 2026 the origin's, in x and z). */
    d0 = (b->cgw[0] - c0[0]) * g0.dir[0] + (b->cgw[1] - c0[1]) * g0.dir[1] + (b->cgw[2] - c0[2]) * g0.dir[2];
    if (d0 > 25.0f) d0 = 25.0f;
    if (d0 < -25.0f) d0 = -25.0f;
    vl = b->vel[0] * g0.dir[0] + b->vel[1] * g0.dir[1] + b->vel[2] * g0.dir[2];
    if (vl < 10.0f) vl = 10.0f;
    nearw = 0.5f * vl + 10.0f;
    farw = 1.5f * vl + 20.0f;
    kmax = 2 * b->aim_slot + 5;
    if (kmax > 20) kmax = 20;
    gi = g0;
    cur = b->wp;
    {
        float l0 = line_lat(&gi.p, line_mode_at(b, &gi.p));
        ap = gi.far_hi - l0;
        am = gi.far_lo - l0;
        bp = gi.road_hi - l0;
        bm = gi.road_lo - l0;
    }
    s = g0.len + d0;
    for (k = 0; k < kmax; k++) {
        if (k > 0) {
            float li = line_lat(&gi.p, line_mode_at(b, &gi.p));
            if (s > farw) break;
            if (s <= nearw) {
                if (gi.far_hi - li < ap) ap = gi.far_hi - li;
                if (gi.far_lo - li > am) am = gi.far_lo - li;
            }
            if (gi.road_hi - li < bp) bp = gi.road_hi - li;
            if (gi.road_lo - li > bm) bm = gi.road_lo - li;
        }
        s += gi.len;
        {
            int nx = follow_next(b, &gi.p, cur);
            if (nx < 0 || !wp_geom(nx, &gi)) break;
            cur = nx;
        }
    }
    if (bm > 0) bm = 0;
    if (bp < 0) bp = 0;
    {
        TrackPoint pc, p0 = g0.p;
        if (!wp_line(b->aim_wp, &pc)) return;
        lc = line_lat(&pc, line_mode_at(b, &pc));
        same = pc.branch == p0.branch;
        dc = pc.dry;
    }
    b->rmin = am + lc;
    b->rmax = ap + lc;
    b->bmin = bm + lc;
    b->bmax = bp + lc;
    b->band_lo_e = b->bmin - dc;
    b->band_hi_e = b->bmax - dc;
    /* The game keeps this far band where the window's was (sub_427F30 writes over sub_425CC0's): a mode that keeps
       only the reachable range finds it until the next waypoint. */
    b->wfar_lo = b->rmin - dc;
    b->wfar_hi = b->rmax - dc;
    if (same) {
        raise_lo(b, b->rmin);
        lower_hi(b, b->rmax);
    }
    lv = b->lam_car - g0.p.dry;
    if (!(b->ob_hi > b->ob_lo)) {
        /* No obstacle mark: the road band once the car is within 2 m of the road's edge on its side (the delay before
           it, 0x5AB4, is -1 from the car's reset: always passed; a recovering or retiring car never comes here). */
        if ((lv < 0 && lv + 2.0f > b->edge_lo) || (lv > 0 && lv - 2.0f < b->edge_hi)) {
            raise_lo(b, b->bmin);
            lower_hi(b, b->bmax);
        }
    } else if (b->ob_at > 0 && wp_geom(b->ob_at - 1, &gi)) {
        /* An obstacle mark (sub_427F30): past it on the side nearer the car's line there, counted from that line and
           put back on the line it follows now. A side is shut (100 m) when the mark reaches the far edge, or, with no
           car alongside on that side, when 3 m beyond the mark does; a side with a car alongside at the end of the last
           tick counts 3 m farther. */
        float my = line_at_wp(b, &gi.p), lo = b->ob_lo, hi = b->ob_hi, top, bot, dh, dl;
        if (hi > gi.far_hi) top = hi + 100.0f;
        else if (g_clock <= b->side_hi || hi + 3.0f <= gi.far_hi) top = hi;
        else top = hi + 100.0f;
        if (lo < gi.far_lo) bot = lo - 100.0f;
        else if (g_clock <= b->side_lo || !(lo - 3.0f < gi.far_lo)) bot = lo;
        else bot = lo - 100.0f;
        dh = top - my + (b->free_hi ? 0 : 3.0f);
        dl = bot - my - (b->free_lo ? 0 : 3.0f);
        if (fabsf(dh) <= fabsf(dl)) {
            dh += (b->free_hi ? 0 : -3.0f) + (b->free_lo ? 0 : 3.0f);
            raise_lo(b, dh + b->lam_line);
        } else {
            dl += (b->free_lo ? 0 : 3.0f) + (b->free_hi ? 0 : -3.0f);
            lower_hi(b, dl + b->lam_line);
        }
    }
}

/* Lateral law and steering, once per tick of 1/40 s.
   Aimed latitude = line latitude at the aimed waypoint + an offset. Only the offset moves at a limited
   rate: toward the bounded line by 0.025 m per tick (0.07 toward a pass in progress), back into the road
   band by (slot + 1) x 0.03 (at least 0.05 per metre outside). The aimed point slides along the line from
   the aimed waypoint by the slot fraction, the latitude added across.
   Steering: on the main line, on the track, with the nose along the waypoint, the angle between the line
   of the nose (from the car's point R, its front: sub_421A30 by sub_595520) and the aimed point, measured where
   the nose line crosses the aimed waypoint's perpendicular,
   over 0.98 x lock; otherwise the plain angle from the nose to the point over the lock. */
static void aim_steer(Bot *b, PhysInput *in) {
    AiVeh *const AV = veh_sel(b);
    WpG gc;
    float lam_l, lam_a, A[3], T[3], d[3], h[3], u[3], n[3], den, steer = 0;
    int mode;
    in->steer = 0;
    if (!b->aim_ok || !wp_geom(b->aim_wp, &gc)) return;
    if (!b->lat_set) {
        b->off1 = b->off2 = 0;
        b->lat_set = 1;
    }
    lam_l = b->lam_line;
    if (b->retired == 1) {
        lam_a = lam_l;
    } else {
        float star = lam_l < b->lo_b ? b->lo_b : (lam_l > b->hi_b ? b->hi_b : lam_l);
        float ostar = star - lam_l, up = 0.025f, down = 0.025f, p, vlo, vhi, x;
        if (b->sigma > 0) up = 0.07f;
        else if (b->sigma < 0) down = 0.07f;
        /* Past an obstacle mark: 0.09 both ways, and the far band alone (sub_421FF0). */
        if (b->ob_hi > b->ob_lo) up = down = 0.09f;
        if (gc.p.branch != 0) b->off2 = 0;
        {
            float bl = b->bmin, bh = b->bmax;
            if (bh < bl) {
                /* Crossed: both at their middle, as the game writes them back (sub_421FF0), for the next walk too. */
                bl = bh = 0.5f * (bl + bh);
                b->band_lo_e = b->band_hi_e = bl - gc.p.dry;
            }
            vlo = b->rmin;
            vhi = b->rmax;
            if (b->ob_hi < b->ob_lo) {
                vlo = sim_fmaxf(b->rmin, bl);
                vhi = sim_fminf(b->rmax, bh);
            }
        }
        p = (float)(b->aim_slot + 1) * 0.03f;
        x = lam_l + b->off1 - vhi;
        if (x > 0 && 0.05f * sim_fmaxf(1.0f, x) > p) p = 0.05f * sim_fmaxf(1.0f, x);
        x = vlo - (lam_l + b->off1);
        if (x > 0 && 0.05f * sim_fmaxf(1.0f, x) > p) p = 0.05f * sim_fmaxf(1.0f, x);
        x = lam_l + b->off2 - vhi;
        if (x > 0) {
            if (0.05f * sim_fmaxf(1.0f, x) > p) p = 0.05f * sim_fmaxf(1.0f, x);
            b->off2 -= 0.05f * sim_fmaxf(1.0f, x);
        }
        x = vlo - (lam_l + b->off2);
        if (x > 0) {
            if (0.05f * sim_fmaxf(1.0f, x) > p) p = 0.05f * sim_fmaxf(1.0f, x);
            b->off2 += 0.05f * sim_fmaxf(1.0f, x);
        }
        /* Alongside: pushed toward the held side by at least 0.075 per metre. */
        if (g_clock < b->side_lo && lam_l + b->off2 < b->lo_b) {
            float gap = b->lo_b - (lam_l + b->off2);
            up = sim_fmaxf(0.075f * sim_fmaxf(1.0f, gap), p);
            b->off2 += 0.25f * gap;
        }
        if (g_clock < b->side_hi && lam_l + b->off2 > b->hi_b) {
            float gap = lam_l + b->off2 - b->hi_b;
            down = sim_fmaxf(0.075f * sim_fmaxf(1.0f, gap), p);
            b->off2 -= 0.25f * gap;
        }
        if (lam_l + b->off1 < vlo) {
            b->off1 += p;
        } else if (lam_l + b->off1 > vhi) {
            b->off1 -= p;
        } else {
            float st = ostar - b->off1;
            if (st > up) st = up;
            if (st < -down) st = -down;
            b->off1 += st;
        }
        /* Alongside: never aim past the car beside. */
        if (b->off1 > b->o1_hi) b->off1 = b->o1_hi;
        if (b->off1 < b->o1_lo) b->off1 = b->o1_lo;
        {
            /* The learned offset of the aimed waypoint (Autocalibrate AI Mode: the AIW's while learning, else its
               <scene>.ini; 0 without either), on the dry line and the main path: added to the line's latitude once the
               offset has stepped, outside the road band and the tick's bounds, and kept in it until the next tick's
               (sub_421FF0 at 0x4223EE..0x42243B). */
            float lo = lrn_lat_at(b, b->aim_wp, &gc.p);
            if (lo != 0) {
                lam_l += lo;
                b->lam_line = lam_l;
            }
        }
        lam_a = lam_l + b->off1;
        if (lam_a < b->rmin) lam_a += 0.1f;
        else if (lam_a > b->rmax) lam_a -= 0.1f;
        /* Rolling formation, 24 and the slot's approach (sub_421FF0, spec_steer 3.6 point 10): the aim held to the tick's
           bounds, the reachable range +- 2 m. A car of a rolling start from the pit lane keeps its file's line out of
           the lane (sub_4292C0, event 5, leaves states 17 and 20 alone): without this the aim jumped onto the file's
           line, 5 m aside at Orchard_Lake_Oval's exit, and the car steered half a radian at 22 m/s. */
        if (b->form == 17 || b->form == 24 || b->form == 25) {
            if (lam_a > b->hi_b) lam_a = b->hi_b;
            else if (lam_a < b->lo_b) lam_a = b->lo_b;
        }
    }
    if (b->force_on) lam_a = b->force_lat;
    if (g_clock < b->shove_until && b->rec == REC_NONE) {
        /* The corner indicator K of this tick's braking walk (+0x3ED8: minus the points' line curvatures, summed while
           under 0.25; spec_erreurs 3, window 0): 1.5 m against its sign. Until 23 November 2026 the port took the road's
           own bend ahead (bend_ahead), whose sign is mostly the opposite of K's (Montreal, the BMW: 19,221 ticks of 26,430
           opposite, 3,251 alike): the offset went the other way. */
        double k = b->bend_all;
        if (fabs(k) > 0.01) lam_a -= k > 0 ? 1.5f : -1.5f;
    }
    b->lat = lam_a;
    b->lat_e = lam_a - gc.p.dry;
    if (lam_a >= b->r_hi || lam_a <= b->r_lo) b->range_dirty = 1;

    /* Aimed point. */
    mode = line_mode_at(b, &gc.p);
    d[0] = gc.dir[0];
    d[1] = gc.dir[1];
    d[2] = gc.dir[2];
    if (mode != 8) {
        float a[3], e[3], m;
        TrackPoint nx;
        if (gc.p.next >= 0 && wp_line(gc.p.next, &nx) && at_lat(b->aim_wp, gc.p.in_lat, a) && at_lat(gc.p.next, nx.in_lat, e)) {
            e[0] -= a[0];
            e[1] -= a[1];
            e[2] -= a[2];
            m = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            if (m > 1.0e-4f) {
                d[0] = e[0] / m;
                d[1] = e[1] / m;
                d[2] = e[2] / m;
            }
        }
    }
    A[0] = gc.p.x + d[0] * gc.len * b->aim_frac;
    A[1] = gc.p.y + d[1] * gc.len * b->aim_frac;
    A[2] = gc.p.z + d[2] * gc.len * b->aim_frac;
    T[0] = A[0] + gc.perp[0] * (lam_a - gc.p.dry);
    T[1] = A[1] + gc.perp[1] * (lam_a - gc.p.dry);
    T[2] = A[2] + gc.perp[2] * (lam_a - gc.p.dry);
    if (!(AV->lock > 0.05f)) return;

    /* The heading of the waypoint step (sub_425CC0, +0x5854..+0x585C): (-sin yaw, sin pitch, -cos yaw), the yaw and the
       pitch the AI's body extracts from its matrix after each pass (sub_593310: pitch -asin of the nose's height, yaw
       the angle of the nose's horizontal part). Its horizontal part is a unit vector whatever the pitch; it is not the
       nose normalised in 3D. Until 21 November 2026 the port took the 3D nose: its horizontal part was cos(pitch) long,
       so in the arc cosine branch (pit lane, off the track, a branch other than 0) the cosine never reached 1 and the
       angle never fell under the pitch: the steering flipped between +pitch / lock and -pitch / lock from tick to tick
       on a straight (Jacksonville500's pit exit, 4 Hz, +-0.015 against the real game's calm wheel, recording 031). */
    h[0] = -sim_sinf(b->yaw);
    h[1] = -b->rot[7];
    h[2] = -sim_cosf(b->yaw);
    u[0] = 0;
    u[1] = 1.0f;
    u[2] = 0;
    {
        TrackPoint w0, wp;
        if (wp_line(b->wp, &w0) && w0.prev >= 0 && wp_line(w0.prev, &wp)) {
            u[0] = wp.nx;
            u[1] = wp.ny;
            u[2] = wp.nz;
        }
    }
    n[0] = u[1] * h[2] - u[2] * h[1];
    n[1] = u[2] * h[0] - u[0] * h[2];
    n[2] = u[0] * h[1] - u[1] * h[0];
    den = n[0] * gc.perp[0] + n[1] * gc.perp[1] + n[2] * gc.perp[2];
    if (gc.p.branch == 0 && b->on_track && den > 0.1f) {
        float t = ((b->ref[0] - A[0]) * n[0] + (b->ref[1] - A[1]) * n[1] + (b->ref[2] - A[2]) * n[2]) / den;
        float X[3], D;
        X[0] = A[0] + gc.perp[0] * t - b->ref[0];
        X[1] = A[1] + gc.perp[1] * t - b->ref[1];
        X[2] = A[2] + gc.perp[2] * t - b->ref[2];
        D = sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
        steer = sim_atan2f((lam_a - gc.p.dry) - t, D) / (0.98f * AV->lock);
    } else {
        float dx = T[0] - b->ref[0], dz = T[2] - b->ref[2], r = sqrtf(dx * dx + dz * dz), c;
        if (r > 1.0e-4f) {
            c = (h[0] * dx + h[2] * dz) / r;
            if (c < 1.0f) {
                float ang = sim_acosf(c < -1.0f ? -1.0f : c);
                if (h[0] * dz - h[2] * dx > 0) ang = -ang;
                steer = ang / AV->lock;
            }
        }
    }
    if (steer != steer) steer = 0;
    if (steer > 1.0f) steer = 1.0f;
    if (steer < -1.0f) steer = -1.0f;
    in->steer = steer;
}

/* Line curvature array of a line mode: dry, inside (6, 7, 12) or outside (9, 10). */
static int line_side(int line) {
    if (line == 6 || line == 7 || line == 12) return 1;
    if (line == 9 || line == 10) return 2;
    return 0;
}

/* The lateral curvature's line of the braking walk's next points (sub_4215B0, which steps the walk to the next point):
   the dry line for the mode 8, the outside for 9 and 10, the inside for any other mode. The walk's first point reads
   its own (line_side: the dry line for a mode other than 6, 7, 9, 10 and 12). The two differ only for a mode the port
   never sets (11, or an AIW's pit lane path other than 6 to 10). */
static int line_side_next(int line) {
    if (line == 8) return 0;
    if (line == 9 || line == 10) return 2;
    return 1;
}

/* Line curvature at a waypoint: the mean of the point and its two neighbours. */
static float kap_avg(int i, int side) {
    TrackPoint p;
    float k;
    int n = 1;
    if (i < 0 || i >= g_geo_n) return 0;
    k = g_kap[side][i];
    if (wp_line(i, &p)) {
        if (p.prev >= 0 && p.prev < g_geo_n) {
            k += g_kap[side][p.prev];
            n++;
        }
        if (p.next >= 0 && p.next < g_geo_n) {
            k += g_kap[side][p.next];
            n++;
        }
    }
    return k / (float)n;
}

/* The lane's limit on: the game's state 9 (sub_42C020), its line speed Vp lowering B (sub_422B20(18), sub_422610), the
   controller's only. A car from the track has it past the XPITIN line (the event 4 of sub_4292C0, lane_entry); one out of
   its garage or its stall once it is back on the lane's line (states 11, 10 and 19 have none); none past the XPITOUT
   line (lane_out, event 5: line speed 500). The braking walk never reads the line speed (sub_429D50): its only lane
   speed is the wp_wpse point's. Until 18 November 2026 the port posed Vp from the pit request on, in the walk too (it
   capped every point of the pit branch), and in the whole branch: at Brianza_JR the cars ran at Vp from the branch's
   start (x 790 m) instead of its wp_wpse point (x 546 m) and its line (x 516 m). */
static int pit_limited(const Bot *b) {
    return g_pit_ms > 0 && b->state == ST_PIT && !b->leaving && !b->exit_phase && !b->lane_out && (b->outbound || b->lane_entry);
}

/* The game's state 8 on the pit branch: a car come from the track, in the lane (the port's ST_PIT from the branch's
   first waypoint), its XPITIN line not crossed yet (sub_42C020 case 8 holds until the event 4 of that line). The safety
   car never crosses the lane's lines (sub_482890 runs for the field's slots): in the lane it stays in this state. */
static int lane_state8(const Bot *b) {
    return b->state == ST_PIT && !b->outbound && !b->lane_entry && !b->to_box;
}

/* The game's state 8 (not the caution's 14): to the pits on the track, or on the pit branch before XPITIN. */
static int bot_state8(const Bot *b) {
    return b->want_pit && b->yel != 14 && (b->state == ST_TRACK || lane_state8(b));
}

/* The game's +0x5880 (sub_42D9D0: the side-by-side release beyond the other's length, and the follow margin with phi):
   4 - a, or 4 since the car's state 8 ran on the track (relax4). */
static float relax_of(const Bot *b) {
    return b->relax4 ? 4.0f : 4.0f - b->aggr;
}

/* The braking walk of the tick, from the waypoint just passed: each point's limit is its corner speed (line
   curvature averaged over three points) x pace - U^2; the speed the car would have there, braking on every
   segment by the available deceleration x a factor that grows with the margin at the segment's start
   (0.025 per m/s, 0.1 to 1, x AIBrakingStiffness), gives a margin at each point. The smallest margin H
   drives the pedals. The walk ends below 0.9 V_min (less the distance off the road) or at 2 m/s. */
/* What the walk reads of its car, taken from the Bot (walk_in): on the steps' thread at the walk itself, or at the start
   of the tick for a walk run ahead on a worker (walk_ahead_*), then compared with what the car has at its walk. out:
   the metres the car is off the road at its waypoint, the only use of its latitude there. Its vehicle and tables, its
   live C_L' (its last pass's), the marks' and the pit lane's state are part of it. */
typedef struct WalkIn {
    float speed, pace_now, out, u_front, margin_until, lat, ob_lo, ob_hi, ob_until, cl;
    /* The car's offsets from its line below and above it, weighted (lateral_offsets), and the road band's room below and
       above the line of the last tick (-B-, B+, from the line point); lines1: the AIW has one driving line. */
    float off_lo, off_hi, room_lo, room_hi;
    int lines1;
    float pos[3], pass_q[3];
    float stall_d; /* Bot.stall_d: the approach's stall distance (0x597C) */
    float draft;   /* the drag the car's wake takes away (drafting): the walk's every deceleration less it */
    int approach;  /* the approach of the stall runs (the flag 0x57A0 and a stall waypoint): approach_stall's test */
    /* slot_on: a grid slot is aimed at (Bot.slot_armed, the game's 0x57BC), its waypoint slot_wp; slot_in, slot_pos:
       Bot's (a slot without its branch) */
    int wp, state, line, sigma, outbound, stop_wp, slot_on, slot_stub, slot_wp, slot_in, want_pit, ob_at;
    int gline; /* the line whose geometry the walk reads (walk_in: the line change's rule) */
    float slot_pos[3];
    int stall_lk; /* Bot.stall_lk: the waypoint the stall's link gives the curvature 0.8, -1 none */
    int self, is_sc, lane_in, learning, lt_n;
    unsigned pt_ver, mk_gen;
    AiVeh *av;
    const PerfT *pt;
    const float *lt_spd;
} WalkIn;

/* What the walk gives its car: full = it walked (else it stopped at once: no l0, a_m stays 1). The walk_v it wrote, in
   its order, are kept apart (walk_vs) when the walk runs ahead. dl: the last step of the limit (+0x3EE0, dl_set when a
   step was walked); bp: a point whose limit is under the car's speed was met (the braking point, +0x56DC). */
typedef struct WalkOut {
    double lr_bend, bend_all, dl;
    float h_now, f1, b_dec, l0, ob_lo, ob_hi, ob_until;
    int ob_at, full, nv, dl_set, bp;
} WalkOut;
#define WALK_STEPS 400

static int walk_follow_next(const WalkIn *w, const TrackPoint *p, int cur) {
    /* follow_next with the pit lane's index of the inputs (lane_entry, taken on the steps' thread). */
    if (w->state == ST_TRACK && w->want_pit && lane_door_of(cur, p, w->lane_in)) return p->pit_to;
    if (slot_into(w->slot_on, w->slot_stub, w->slot_wp, p)) return p->pit_to;
    return p->next >= 0 && p->next != cur ? p->next : -1;
}

/* lrn_spd_at with the inputs: the learned offset of a point, from the car's learned file, or the session's own table
   while the AI learns (no walk is run ahead then). */
static float walk_lrn_spd_at(const WalkIn *w, int i, const TrackPoint *p) {
    if (w->line != 8 || p->branch != 0 || i < 0) return 0;
    if (w->learning) return i < g_lrn_n ? g_lrn_spd[i] : 0;
    return i < w->lt_n && w->lt_spd ? w->lt_spd[i] : 0;
}

/* A live mark ahead: the marker's speed, widened by (1 + metres outside its band), brings the limit down to
   v - (v - vm - 1)^2 / v once the car is more than 1.1 m/s faster. */
static float walk_mark_cut(const WalkIn *w, int k, float lim, float v) {
    float lo, hi, out, vm, c;
    if (k < 0 || k >= g_mk_n || !(g_mk_until[k] > g_clock) || g_mk_who[k] == w->self) return lim;
    lo = g_mk_lo[k] + 0.5f;
    hi = g_mk_hi[k] - 0.5f;
    out = 0;
    /* A full-width mark (band inverted, under the caution) gives no relief off its band. */
    if (g_mk_lo[k] > g_mk_hi[k]) {
    } else if (w->lat < lo) out = lo - w->lat;
    else if (w->lat > hi) out = w->lat - hi;
    vm = g_mk_v[k] * (1.0f + out);
    if (!(v > vm + 1.1f)) return lim;
    c = v - (v - vm - 1.0f) * (v - vm - 1.0f) / v;
    if (c < 0) c = 0;
    return c < lim ? c : lim;
}

/* The car's offsets from its line for the braking walk (sub_429D50 at 0x42A540, spec_speed 7), from the line point of
   each latitude's waypoint: d1 = the car's latitude at its waypoint (this tick) - the line's at the aimed waypoint (this
   tick), d2 = the aimed latitude (the last tick's) - the line's; below = max(0, -d1, -d2), above = max(0, d1, d2). With
   one driving line, 3.5 m more above while a car runs alongside below, and below while one runs above; x 2.5 for a
   front-wheel drive; then x slowwhenpushed, x (1 - AI Realism) while passing on the side the last walk's bend turns to
   (past 0.25). None at 15 m/s or less, nor for the safety car. */
static void lateral_offsets(const Bot *b, int is_sc, const PerfT *pt, float *lo, float *hi) {
    TrackAi setup;
    float d1, d2, s;
    *lo = *hi = 0;
    if (is_sc || !(b->speed > 15.0f)) return;
    d1 = b->lam_car_e - b->lam_line_e;
    d2 = b->lat_e - b->lam_line_e;
    *lo = sim_fmaxf(0, sim_fmaxf(-d1, -d2));
    *hi = sim_fmaxf(0, sim_fmaxf(d1, d2));
    if (g_lines == 1) {
        if (g_clock < b->side_lo) *hi += 3.5f;
        if (g_clock < b->side_hi) *lo += 3.5f;
    }
    if (pt->drive == 2) {
        *lo *= 2.5f;
        *hi *= 2.5f;
    }
    track_ai(&setup);
    s = setup.slow;
    if ((b->sigma < 0 && b->bend_all < -0.25) || (b->sigma > 0 && b->bend_all > 0.25)) s *= 1.0f - settings_value("AI Realism", 0.5f);
    *lo *= s;
    *hi *= s;
}

/* A curvature with its radius taken in by the larger offset, at most 30 % (sub_429D50 at 0x42A730 and 0x42AC2A):
   whichever way the corner turns, the car off its line sees it tighter. */
static float offset_curv(float kap, float lo, float hi) {
    float m = lo > hi ? lo : hi, r, r2;
    if (kap == 0) return kap;
    r = 1.0f / kap;
    if (r > 0) r2 = 0.3f * r < m ? r - 0.3f * r : r - m;
    else r2 = -0.3f * r < m ? r + -0.3f * r : r + m;
    return r2 != 0 ? 1.0f / r2 : kap;
}

/* The car's inputs of its walk, as they stand. */
/* The approach of the stall runs (sub_429D50 at 0x42A0F0: the approach flag 0x57A0 and a stall waypoint 0x56EC): a car
   in the lane going to its stall (approach_stall). */
static int approach_on(const Bot *b) {
    return b->state == ST_PIT && !b->outbound && b->stop_wp >= 0 && !b->to_box && b->stall_g >= 0;
}

/* The drafting term (sub_593CF0, spec_peloton2 8.4): the drag the car's wake takes away, (V^2 - (V - W.a)^2) x the
   tables' drag k_t (0x37F4) / m, a the car's z axis in the world (the object's matrix, its third column), V its velocity
   along it (0x28C4, the velocity in the car's axes), W its wake (0x3308: the mean of its two samples, world air speed);
   V and W.a along the same axis, so a car in a wake moving its way gets a positive term, a car alone 0. The game takes it
   off the braking walk's deceleration at every step (sub_429D50 at 0x42B00F, so off b too), off the pedals' coasting
   band (sub_4217B0) and, with several driving lines, a quarter of it off the pack's V_c (sub_42D9D0 at 0x42E9CB). Until
   27 November 2026 the port had none of it (the real game's race 043 against the port, manual "AI: the pack against the
   real game's race 043, and the partner under a pending caution"). Read by the walk (WalkIn.draft) and the controller. */
static float drafting(const Bot *b, const PerfT *pt) {
    float v, wa, r;
    if (!b || !pt || !(pt->m > 1.0f)) return 0;
    v = b->vel[0] * b->rot[6] + b->vel[1] * b->rot[7] + b->vel[2] * b->rot[8];
    wa = b->wake[2] * b->rot[8] + b->wake[1] * b->rot[7] + b->wake[0] * b->rot[6];
    r = v - wa;
    return (v * v - r * r) * pt->kt / pt->m;
}

static void walk_in(const Bot *b, int self, const void *car, WalkIn *w) {
    TrackPoint w0;
    AiVeh *av = veh_of(b);
    memset(w, 0, sizeof(*w));
    w->av = av;
    w->pt = (b && b->perf.ok) ? &b->perf : &av->perf;
    w->pt_ver = w->pt->ver;
    w->cl = car ? phys_state_lift(car) : phys_ai_lift_now();
    w->mk_gen = g_mk_gen;
    w->lane_in = lane_entry();
    w->self = self;
    w->is_sc = self == SC_I;
    w->learning = g_learning;
    w->lt_n = b->lt_n;
    w->lt_spd = b->lt_spd;
    w->speed = b->speed;
    w->pace_now = b->pace_now;
    {
        /* The tyre use the walk takes off every limit (squared): the mean demand u of the two front tyres at the car's
           last pass, uncapped, as the game's tick writes it just before the walk (sub_4318C0 at 0x431A75, +0x3E7C;
           spec_speed 3.3 b). Saturated fronts (u 2 to 5 under braking into a corner) lower every limit by 4 to 25 m/s
           until they grip again. Until 18 November 2026 the port took the slip reaction's 0.7/0.3 blend capped at 1
           (the value the pedal block leaves there after the walk): at most 1 m/s. */
        float u[4];
        phys_state_tyre_use(car, u);
        w->u_front = 0.5f * (u[0] + u[1]);
    }
    w->margin_until = b->margin_until;
    w->lat = b->lat;
    w->ob_lo = b->ob_lo;
    w->ob_hi = b->ob_hi;
    w->ob_until = b->ob_until;
    w->ob_at = b->ob_at;
    memcpy(w->pos, b->ref, sizeof(w->pos));
    memcpy(w->pass_q, b->pass_q, sizeof(w->pass_q));
    w->stall_d = b->stall_d;
    w->draft = drafting(b, w->pt);
    w->approach = approach_on(b);
    w->wp = b->wp;
    w->state = b->state;
    w->line = b->line;
    /* The line whose curvatures, crest and banking the walk reads (sub_429D50 at 0x429E2D): while a line change fades in
       (the weight 0x5AA4 above 0), the line of the two that is not the dry line's mode 8: the new one when the car leaves
       8, the old one (0x58FC) when it comes back to 8; the mode 12 is walked as 7 (the line being 12, whatever the
       change). The learned offsets read the line itself. Until 27 November 2026 the port walked the new line at once: a
       car going back to the dry line planned the dry line's corners while still on the other. */
    w->gline = b->line;
    if (b->fade_w > 0) {
        if (b->fade_old != 8 && b->line == 8) w->gline = b->fade_old;
    }
    if (b->line == 12) w->gline = 7;
    w->sigma = b->sigma;
    w->outbound = b->outbound;
    w->stop_wp = b->stop_wp;
    /* The stall's link; with ~AI Turns Into Its Stall a stall without one slows the walk at the lane point nearest it
       (stop_wp), as a stub's link (the port's walk until 23 November 2026). */
    w->stall_lk = b->stall_turn ? b->stop_wp : b->stall_lk;
    w->slot_on = b->slot_armed;
    w->slot_stub = b->slot_stub;
    w->slot_wp = b->slot_wp;
    w->slot_in = b->slot_in;
    memcpy(w->slot_pos, b->slot_pos, sizeof(w->slot_pos));
    w->want_pit = b->want_pit;
    lateral_offsets(b, w->is_sc, w->pt, &w->off_lo, &w->off_hi);
    w->room_lo = -b->band_lo_e;
    w->room_hi = b->band_hi_e;
    w->lines1 = g_lines == 1;
    if (w->wp >= 0 && w->wp < g_geo_n && wp_line(w->wp, &w0) && w0.width_l > 0.5f && w0.width_r > 0.5f) {
        if (b->lam_car < -w0.width_l) w->out = -w0.width_l - b->lam_car;
        else if (b->lam_car > w0.width_r) w->out = b->lam_car - w0.width_r;
    }
}

/* The braking walk of the tick, from the waypoint just passed: each point's limit is its corner speed (line
   curvature averaged over three points) x pace - U^2; the speed the car would have there, braking on every
   segment by the available deceleration x a factor that grows with the margin at the segment's start
   (0.025 per m/s, 0.1 to 1, x AIBrakingStiffness), gives a margin at each point. The smallest margin H
   drives the pedals. The walk ends below 0.9 V_min (less the distance off the road) or at 2 m/s.
   From the inputs w alone, the car's corner speed cache cv and the track; the walk_v it sets go to walk_v (the steps'
   thread) or, in their order, to the list nx / rv (a worker). Reads nothing else that the controllers change. */
static void plan_walk(const WalkIn *w, WalkEnv *E, CvEntry *cv, int aim_wp, float *walk_v, int *list_nx, float *list_rv, double *list_bend,
                      WalkOut *o) {
    const AiVeh *av = w->av;
    const PerfT *pt = E->pt;
    TrackPoint p, q, w0;
    TrackAi setup;
    int cur, side, side_n, k, stall_mode, stopped = 0, mk_cur = -1, mk_nx;
    float v = w->speed, R, H = 9999.0f, bdec = -1.0f, f1 = 1.0f, pace, vth, Lk, kd, kap, Lraw;
    double bend;
    o->h_now = 0;
    o->f1 = 1.0f;
    o->b_dec = 1.0f;
    o->full = 0;
    o->nv = 0;
    o->lr_bend = 0;
    o->bend_all = 0;
    o->dl = 0;
    o->dl_set = 0;
    o->bp = 0;
    o->l0 = 0;
    o->ob_at = w->ob_at;
    o->ob_lo = w->ob_lo;
    o->ob_hi = w->ob_hi;
    o->ob_until = w->ob_until;
    if (!av->lim || !pt->ok || w->wp < 0 || w->wp >= g_geo_n || !wp_line(w->wp, &w0)) {
        if (g_clock > o->ob_until) {
            o->ob_at = 0;
            o->ob_lo = 1.0f;
            o->ob_hi = -1.0f;
        }
        return;
    }
    o->full = 1;
    track_ai(&setup);
    kd = g_clock < w->margin_until ? 0.65f : sim_fminf(setup.stiff[pt->drive], 1.0f);
    /* Within 30 m of the stall by the approach's distance, the main loop's segments take 0.6 (sub_429D50 at 0x42A1C3,
       spec_garage 10.7). */
    if (w->approach && w->stall_d < 30.0f) kd = 0.6f;
    side = w->state == ST_TRACK ? line_side(w->gline) : 0;
    side_n = w->state == ST_TRACK ? line_side_next(w->gline) : 0;
    pace = (w->sigma != 0 || g_lines > 1) ? 1.0f : (w->pace_now > 0 ? w->pace_now : 1.0f);
    stall_mode = w->state == ST_PIT && !w->outbound && w->stop_wp >= 0;
    vth = 0.9f * av->vmin - w->out;
    /* No threshold with a grid slot aimed at (sub_429D50 reads 0x57BC, not the state: the slot stays aimed when the pit
       exit's event turns a 25 into a 6, sub_4292C0). */
    if (vth < 0 || w0.branch != 0 || stall_mode || w->slot_on) vth = 0;
    /* From the waypoint just passed. */
    cur = w->wp;
    p = w0;
    if (w0.prev >= 0 && w0.prev < g_geo_n && wp_line(w0.prev, &q) && (q.next == w->wp || q.pit_to == w->wp)) {
        cur = w0.prev;
        p = q;
    }
    R = v < 0.1f ? 0 : v;
    /* The stall's link (the lane point beside a stall stub) gets the curvature 0.8 while the car heads for its stall
       (sub_429D50: the stall waypoint's +0x19C); a stall waypoint without a link (no stub) gives no point the 0.8. Until
       23 November 2026 the port gave it to the lane point nearest PitPos (stop_wp), stub or not. */
    kap = (stall_mode && w->stall_lk >= 0 && cur == w->stall_lk) ? 0.8f : kap_avg(cur, p.branch == 0 ? side : 0);
    if (w->lines1 && (w->off_lo != 0 || w->off_hi != 0)) {
        /* The point just passed (one driving line only; with several, no offset here): each offset x (1 + its metres
           past that point's road edge from its line point), then the corner taken in (sub_429D50 at 0x42A6BE). */
        float rlo, rhi, elo, ehi, lo, hi;
        road_band(&p, &rlo, &rhi);
        elo = sim_fmaxf(0, fabsf(w->off_lo) - (p.dry - rlo));
        ehi = sim_fmaxf(0, w->off_hi - (rhi - p.dry));
        lo = sim_fmaxf(w->off_lo, (1.0f + elo) * w->off_lo);
        hi = sim_fmaxf(w->off_hi, (1.0f + ehi) * w->off_hi);
        kap = offset_curv(kap, lo, hi);
    }
    {
        /* The learned speed offset of the point (Autocalibrate AI Mode), before the tyre use (0x42A850). */
        float lo = walk_lrn_spd_at(w, cur, &p);
        Lk = lo != 0 ? e_cv_cached(E, cv, kap, cur, p.branch == 0 ? side : 0) * pace + lo - w->u_front * w->u_front
                     : e_cv_cached(E, cv, kap, cur, p.branch == 0 ? side : 0) * pace - w->u_front * w->u_front;
    }
    /* The bend summed from here to the aimed point (+0x3ED8, +0x3EE8), both reset before each walk. */
    bend = 0;
    o->lr_bend = 0;
    if (Lk < 0) Lk = 0;
    /* The waypoint's speed event (wp_wpse 1 or 7, sub_429D50): its limit is the lane's Vp in place of its corner speed,
       for every car but the safety car, whatever its state; no mark is ever posted there (mark_open). The car from the
       track comes down the pit entry at its pace and brakes to pass this point at Vp, before the XPITIN line. The safety
       car's walk therefore has no lane speed at all: the special car skips that point and the marks (sub_429D50), and
       no XPITIN line reaches it (sub_482890 runs for the field's slots only; the safety car's branch of the XPITIN event,
       sub_5B2910 and its line 12, is never reached). In the lane it drives on its line speed (Vf, or 500 once it has
       driven on the track since its pit request) and on its walk, down to the stop at its place ([AUX] 1). Until
       21 November 2026 the port capped its lane points at Vp (the port's old rule for every car).
       The event is read only for the walk's later points (the speed pointer +0x1C8 under its deadline +0x74, in the
       loop of sub_429D50), never for its first point, the waypoint just passed, whose limit is its corner speed less the
       front tyres' use (or the slot's threshold): once the car's nose is past the point, nothing slows it there. The
       real game's recordings 035, 037 and 039 (Brianza_JR): the brake let go in the 1/40 s the nose passes the point
       (the BMW at 23.1 m/s, the Hammer at 22.8), then the throttle at once. Until 23 November 2026 the port gave the
       first point Vp too: the car kept braking 5 m past the point, down to 21.8 m/s. */
    /* The first point on the grid slot a formation stop aims at (0x57BC, the slot's waypoint) takes the walk's threshold,
       as every later point there does (sub_429D50 at the start point and in the walk; spec_speed 3.3 b): the car brakes
       for the slot it is on. Until 19 November 2026 (evening) only the later points did. */
    if (w->slot_on && w->slot_stub && cur == w->slot_wp) Lk = vth;
    /* No limit of 0 at the stall's lane waypoint: the game's first point takes the walk's threshold only on the grid
       slot of a formation stop (0x57BC, sub_429D50; spec_formation_stop), not on the stall, whose lane waypoint only gets
       the curvature 0.8 (a few m/s); the approach's own brake stops the car within 0.5 m of the stall or past it
       (approach_stall). Until 19 November 2026 the port held the car at 0 from that waypoint: measured from the car's
       nose (spec_steer 3.8 bis) the car stood 0.8 to 1.3 m short of its stall, in gear at the holding throttle, until
       the session's end. */
    o->l0 = Lk;
    Lraw = Lk;
    if (v > vth) {
        for (k = 0; k < WALK_STEPS; k++) {
            float g = Lk - R, f, d, ds, tau, Ln, kn, df;
            int nx, same;
            if (g < H) H = g;
            /* The smallest margin so far, at or under 0, on a marked point: that mark becomes the obstacle. */
            if (mk_cur >= 0 && g <= 0 && H >= g) {
                o->ob_at = mk_cur + 1;
                o->ob_lo = g_mk_lo[mk_cur];
                o->ob_hi = g_mk_hi[mk_cur];
                o->ob_until = g_clock + 2.0f;
            }
            if (w->slot_on && !w->slot_stub && cur == w->slot_wp && (k > 0 || w->slot_in)) {
                /* A slot without its branch (~AI Parks On Its Grid Slot): the step into it from the point it is taken
                   to hang from, as into a slot's one-point branch (a step off the line: the straight distance, less at
                   the first step what the car has covered past that point, and the factor 0.25), its limit 0 (the
                   braking point met), and the walk ends there (the branch's point is its own next). From the point
                   only once the car is in the branch (advance): a car that got its slot past that point (at the
                   line's crossing, or handed to the AI on its slot) does not see it before its next pass, as a car
                   past a branch's point. */
                float sx = w->slot_pos[0] - p.x, sy = w->slot_pos[1] - p.y, sz = w->slot_pos[2] - p.z;
                f = 0.25f;
                ds = sqrtf(sx * sx + sy * sy + sz * sz);
                d = e_decel_at(E, R, g_kap[0][cur], cur) - w->draft;
                if (k == 0) {
                    float gx = w->pos[0] - w->pass_q[0], gy = w->pos[1] - w->pass_q[1], gz = w->pos[2] - w->pass_q[2];
                    bdec = d;
                    f1 = f;
                    if (cur != w->wp) ds -= sqrtf(gx * gx + gy * gy + gz * gz);
                    if (ds < 0.01f) ds = 0.01f;
                }
                o->bp = 1;
                df = d * f;
                if (df > 1.0e-4f) tau = (sqrtf(R * R + 4.0f * df * ds) - R) / (2.0f * df);
                else tau = R > 0.1f ? ds / R : 0;
                R -= tau * df;
                if (R < 2.0f) R = 0;
                if (R <= vth) {
                    stopped = 1;
                    break;
                }
                if (-R < H) H = -R;
                break;
            }
            nx = walk_follow_next(w, &p, cur);
            if (nx < 0 || nx >= g_geo_n || !wp_line(nx, &q)) break;
            kn = ((stall_mode && w->stall_lk >= 0 && nx == w->stall_lk) || q.next < 0) ? 0.8f : kap_avg(nx, q.branch == 0 ? side_n : 0);
            if (fabs(bend) < 0.25) bend -= kn;
            if (nx == aim_wp) o->lr_bend = bend;
            if (w->off_lo != 0 || w->off_hi != 0) {
                /* Each offset x (1 + its metres past the room on its side)^2, the room the lesser of the last tick's road
                   band from the line and this point's road edge from its line point; then the corner taken in
                   (sub_429D50 at 0x42AB60). The bend above keeps the point's own curvature. */
                float rlo, rhi, elo, ehi, lo, hi;
                road_band(&q, &rlo, &rhi);
                elo = sim_fmaxf(0, fabsf(w->off_lo) - sim_fminf(w->room_lo, q.dry - rlo));
                ehi = sim_fmaxf(0, w->off_hi - sim_fminf(w->room_hi, rhi - q.dry));
                lo = sim_fmaxf(w->off_lo, (1.0f + elo) * (1.0f + elo) * w->off_lo);
                hi = sim_fmaxf(w->off_hi, (1.0f + ehi) * (1.0f + ehi) * w->off_hi);
                kn = offset_curv(kn, lo, hi);
            }
            {
                /* The corner speed kept as returned (a float), the product with the pace never stored on its own (the game
                   keeps it in its FPU registers; the PC's evaluation in double so too). On the line's lateral curvature
                   but always the dry line's vertical curvature, gravity and grip of the point (sub_424570 passes the
                   point's +0xBC, +0xC0 and +0xCC to sub_59A3F0, whatever the line; the vertical curvature and gravity
                   sub_4215B0 returns for the line are not read): on the inside or the outside, only the walk's first
                   point takes that line's crest and banking. Until 27 November 2026 the port took the line's for every
                   point. */
                float lo = walk_lrn_spd_at(w, nx, &q), cvv = e_cv_cached(E, cv, kn, nx, 0);
                /* The limit's step (+0x3EE0): this point's corner speed x the pace less the last point's limit as the walk
                   keeps it (the first point's, then each point's floored corner speed less the tyres' use, without what
                   comes after). */
                o->dl = (double)cvv * pace - (double)Lraw;
                o->dl_set = 1;
                Ln = lo != 0 ? cvv * pace + lo - w->u_front * w->u_front : cvv * pace - w->u_front * w->u_front;
                Lraw = cvv * pace - w->u_front * w->u_front;
                if (Lraw < 0) Lraw = 0;
            }
            if (Ln < 0) Ln = 0;
            /* The braking point (+0x56DC): the first point whose limit is under the car's speed (before the lane's speed
               and the marks; sub_429D50). */
            if (!o->bp && ((w->slot_on && w->slot_stub && nx == w->slot_wp) ? 0 : Ln) < v) o->bp = 1;
            if (q.wpse && !w->is_sc) Ln = g_pit_ms;
            if (w->slot_on && w->slot_stub && nx == w->slot_wp) Ln = 0;
            /* The marks of the others (not the safety car's walk: sub_429D50 skips them for the special car); a mark on
               the obstacle's waypoint renews its band and its 2 s. */
            mk_nx = -1;
            if (!w->is_sc && nx < g_mk_n && g_mk_until[nx] > g_clock && g_mk_who[nx] != w->self) {
                mk_nx = nx;
                if (o->ob_at == nx + 1) {
                    o->ob_lo = g_mk_lo[nx];
                    o->ob_hi = g_mk_hi[nx];
                    o->ob_until = g_clock + 2.0f;
                }
                Ln = walk_mark_cut(w, nx, Ln, v);
            }
            same = q.branch == p.branch && nx == p.next;
            if (same && p.branch == 0) {
                f = sim_fminf(1.0f, 0.025f * sim_fmaxf(g, 0)) * kd;
                if (f < 0.1f) f = 0.1f;
                ds = g_len3[cur];
            } else if (same) {
                /* A segment on a branch (sub_429D50 at 0x42AE42): 0.5 outside a race; in a race 1 when the stall's
                   distance the approach keeps (0x597C) is 35 m or more, else 0.75: one value for every branch segment
                   of the walk, 0.75 on the pit entry before the approach starts (0 since the last stop or placement)
                   and within 35 m of the stall (spec_garage 10.7). Until 23 November 2026 the port took each walk
                   point's distance to PitPos. */
                f = g_race.race ? (w->stall_d >= 35.0f ? 1.0f : 0.75f) : 0.5f;
                ds = g_len3[cur];
            } else {
                float dx = q.x - p.x, dy = q.y - p.y, dz = q.z - p.z;
                f = 0.25f;
                ds = sqrtf(dx * dx + dy * dy + dz * dz);
            }
            /* Less the drag the wake takes away (sub_429D50 at 0x42B00F; drafting). */
            d = e_decel_at(E, R, g_kap[0][cur], cur) - w->draft;
            if (k == 0) {
                float gx = w->pos[0] - w->pass_q[0], gy = w->pos[1] - w->pass_q[1], gz = w->pos[2] - w->pass_q[2];
                bdec = d;
                f1 = f;
                if (cur != w->wp) ds -= sqrtf(gx * gx + gy * gy + gz * gz);
                if (ds < 0.01f) ds = 0.01f;
            }
            df = d * f;
            if (df > 1.0e-4f) tau = (sqrtf(R * R + 4.0f * df * ds) - R) / (2.0f * df);
            else tau = R > 0.1f ? ds / R : 0;
            R -= tau * df;
            if (R < 2.0f) R = 0;
            if (walk_v) {
                walk_v[nx] = R;
            } else if (list_nx) {
                list_nx[o->nv] = nx;
                list_rv[o->nv] = R;
                list_bend[o->nv] = bend;
                o->nv++;
            }
            cur = nx;
            p = q;
            Lk = Ln;
            mk_cur = mk_nx;
            if (R <= vth) {
                stopped = 1;
                break;
            }
        }
        if (stopped) H = sim_fminf(H, sim_fmaxf(v, 10.0f));
    } else {
        H = sim_fmaxf(v, 10.0f);
    }
    if (g_clock > o->ob_until) {
        o->ob_at = 0;
        o->ob_lo = 1.0f;
        o->ob_hi = -1.0f;
    }
    if (bdec < 0) bdec = e_decel_at(E, v, g_kap[0][w->wp], w->wp);
    o->bend_all = bend;
    o->h_now = H;
    o->f1 = f1;
    o->b_dec = bdec;
}

/* ---- The braking walks run ahead (port; PORTING "Cost of the simulation", item 1 of chantier 9) ----
   A car's walk reads its own inputs (WalkIn) and the track; the controllers before it in the tick change them only
   rarely (simscan: of what the walk reads, the controller loop writes the selection of the current vehicle and tables,
   AV and PT, the live C_L' and the cache's counters, which the walk takes from its WalkIn and WalkEnv, the marks, the
   pit lane's index, and the car's own fields). So at the start of the tick every car's walk is given to the steps'
   workers on its inputs as they stand; at its walk the car compares its inputs then and now (the whole WalkIn,
   bit by bit, the marks' count of writes included): the same, it takes the walk done ahead (its outputs, then its
   walk_v in their order, at its place in the order of the cars); else it walks again on the steps' thread, as it always
   did. The result is the serial one to the bit, whatever the workers. "walkcheck" (test word) walks again every walk
   taken from ahead and compares. */
typedef struct WalkJob {
    WalkIn in;
    WalkEnv env;
    WalkOut out;
    int nx[WALK_STEPS];
    float rv[WALK_STEPS];
    double bend[WALK_STEPS];
    int done;  /* the worker's (release) */
    int on;    /* given in this tick */
} WalkJob;
static WalkJob **g_walk_job;
static int g_walk_room, g_walk_check;
static unsigned g_walk_ahead, g_walk_taken, g_walk_again, g_walk_waits, g_walk_checked, g_walk_bad;
/* ~AI Walk Ahead -1 (port): the first 8 blocks of 64 ticks of a session alternate the walks on the steps' thread and
   ahead; a tick's cost is the steps' thread's time from its controllers to the end of its workers' work (the controllers
   with their walks, the wait for the passes and walks ahead); then the faster per tick stays. */
#define WAB_BLOCK 64
#define WAB_BLOCKS 8
static struct {
    int block, n, kept; /* kept: -1 not yet, 0 on the steps' thread, 1 ahead */
    uint64_t us[2];
    unsigned ticks[2];
} g_wab = {0, 0, -1, {0, 0}, {0, 0}};
static int g_wab_mode; /* this tick's: walks ahead */
static uint64_t g_wab_t0;

/* A new field: the A/B again. */
static void walk_ab_reset(void) {
    memset(&g_wab, 0, sizeof(g_wab));
    g_wab.kept = -1;
}

void ai_test_walkcheck(int on) {
    g_walk_check = on;
}

/* Test word "telem" (port tool; PORTING "The port's telemetry"): while the AI drives the player's car, one row per AI
   tick in <own root>/UserData/LOG/rfvita_telem_NNN.csv (the first free number), with the columns, units and formats
   of the game's recorder (tools/telemetry/rfvita_telemetry.cpp). The game sends TelemInfoV2 after each general
   pass of 1/40 s while the car is of type 1 (sub_4625A0 at 0x462B52, sub_460E80), filled from the AI object
   (sub_596F10, sub_596BA0, sub_596B60): the AI's pedals and command as its physics took them (the throttle its last
   pass's pedal +0x2934: held by the limiter's band, the gear change's regulator while one runs), the gear in mesh
   (neutral during a change), clutch 0, clutch rpm =
   engine rpm, rev limit 0 (not written for the AI), steering arm force 0; per wheel spin, compression, load, the tyre
   force along the car's x, grip fraction and tread; ride height, brake temperature, pressure and tread temperatures 0.
   The file is written on the steps' thread, after the tick. */
static struct {
    int on, fd;
    double t;
    char veh[96], track[96];
} g_telem = {0, -1, 0, "", ""};

void ai_test_telem(int on) {
    g_telem.on = on;
}

void ai_telem_names(const char *veh, const char *track) {
    snprintf(g_telem.veh, sizeof(g_telem.veh), "%s", veh ? veh : "");
    snprintf(g_telem.track, sizeof(g_telem.track), "%s", track ? track : "");
}

static void telem_put(const char *s) {
    if (g_telem.fd >= 0) plat_write(g_telem.fd, s, strlen(s));
}

static void telem_open(void) {
    char dir[PATH_CAP], path[PATH_CAP + 32];
    int n;
    snprintf(dir, sizeof(dir), "%s/UserData/LOG", plat_own_root(apps_root()));
    make_dirs(dir);
    for (n = 0; n < 1000; n++) {
        FsStamp st;
        snprintf(path, sizeof(path), "%s/rfvita_telem_%03d.csv", dir, n);
        if (!fs_stamp(path, &st)) break;
    }
    g_telem.fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    g_telem.t = 0;
    if (g_telem.fd < 0) {
        g_telem.on = 0;
        return;
    }
    telem_put("t,dt,vehicle,track,throttle,brake,steer,clutch,gear,rpm,clutch_rpm,max_rpm,fuel,"
              "px,py,pz,vx,vy,vz,ax,ay,az,wx,wy,wz,ox0,ox1,ox2,oy0,oy1,oy2,oz0,oz1,oz2,steer_arm");
    for (n = 0; n < 4; n++) {
        static const char *const names[4] = {"fl", "fr", "rl", "rr"};
        char head[256];
        const char *p = names[n];
        snprintf(head, sizeof(head), ",%s_rot,%s_defl,%s_ride,%s_load,%s_lat,%s_grip,%s_brake_t,%s_press,%s_t0,%s_t1,%s_t2,%s_wear",
                 p, p, p, p, p, p, p, p, p, p, p, p);
        telem_put(head);
    }
    telem_put("\n");
}
static void telem_row(const PhysInput *in, float dt) {
    PhysTelem t;
    char line[1600];
    int n, w;
    if (!phys_telem(&t)) return;
    if (g_telem.fd < 0) telem_open();
    if (g_telem.fd < 0) return;
    g_telem.t += (double)dt;
    n = snprintf(line, sizeof(line), "%.4f,%.4f,\"%s\",\"%s\",%.4f,%.4f,%.4f,%.4f,%ld,%.1f,%.1f,%.1f,%.3f,", g_telem.t, (double)dt,
                 g_telem.veh, g_telem.track, (double)t.pedal, (double)in->brake, (double)in->steer, 0.0, (long)t.gear,
                 (double)t.rpm, (double)t.rpm, 0.0, (double)t.fuel);
    n += snprintf(line + n, sizeof(line) - (size_t)n, "%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,", (double)t.pos[0],
                  (double)t.pos[1], (double)t.pos[2], (double)t.lvel[0], (double)t.lvel[1], (double)t.lvel[2], (double)t.lacc[0],
                  (double)t.lacc[1], (double)t.lacc[2], (double)t.lrot[0], (double)t.lrot[1], (double)t.lrot[2]);
    n += snprintf(line + n, sizeof(line) - (size_t)n, "%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.2f", (double)t.ori[0],
                  (double)t.ori[1], (double)t.ori[2], (double)t.ori[3], (double)t.ori[4], (double)t.ori[5], (double)t.ori[6],
                  (double)t.ori[7], (double)t.ori[8], 0.0);
    for (w = 0; w < 4; w++)
        n += snprintf(line + n, sizeof(line) - (size_t)n, ",%.4f,%.5f,%.5f,%.1f,%.1f,%.4f,%.1f,%.1f,%.1f,%.1f,%.1f,%.4f", (double)t.w_rot[w],
                      (double)t.w_defl[w], 0.0, (double)t.w_load[w], (double)t.w_lat[w], (double)t.w_grip[w], 0.0, 0.0, 0.0, 0.0, 0.0,
                      (double)t.w_wear[w]);
    snprintf(line + n, sizeof(line) - (size_t)n, "\n");
    telem_put(line);
}

static void walk_item(void *arg, int k, int lane) {
    WalkJob *j = g_walk_job[k];
    Bot *b = k == SC_I ? sc_bot() : &g_bot[k];
    (void)arg;
    (void)lane;
    plan_walk(&j->in, &j->env, b->cv, -1, 0, j->nx, j->rv, j->bend, &j->out);
    __atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);
}

/* The walk with the car's live C_L' (the car's state is the loaded one): taken from ahead when its inputs are the same,
   else walked here. */
/* The waypoint nearest the car's CG, whose geometry the step's acceleration estimate reads (sub_425CC0 -> sub_593F50 ->
   sub_41AEE0 as landmarks): from a waypoint near the car, forward while the horizontal distance from the CG to the
   waypoint's centre (wp_pos) falls, then back from it the same way. The game starts from the one it found last (searching
   again once the CG has moved 0.25 m) and, off a waypoint's box, looks at every waypoint; the port starts from the car's
   current waypoint, ahead of its nose, which gives the same waypoint on the track. Until 19 November 2026 (evening) the
   port took the current waypoint itself, one or two ahead of the CG's. */
static int cg_waypoint(const Bot *b) {
    TrackPoint p, q;
    float c[3], best, d;
    int found = b->wp, cur, nx, guard;
    if (b->wp < 0 || !wp_line(b->wp, &p)) return b->wp;
    wp_center(&p, c);
    best = (b->cgw[0] - c[0]) * (b->cgw[0] - c[0]) + (b->cgw[2] - c[2]) * (b->cgw[2] - c[2]);
    for (cur = b->wp, guard = 0; guard < 64 && wp_line(cur, &q) && (nx = q.next) >= 0 && nx != cur && wp_line(nx, &q); guard++) {
        wp_center(&q, c);
        d = (b->cgw[0] - c[0]) * (b->cgw[0] - c[0]) + (b->cgw[2] - c[2]) * (b->cgw[2] - c[2]);
        if (d >= best) break;
        best = d;
        found = cur = nx;
    }
    for (cur = b->wp, guard = 0; guard < 64 && wp_line(cur, &q) && (nx = q.prev) >= 0 && nx != cur && wp_line(nx, &q); guard++) {
        wp_center(&q, c);
        d = (b->cgw[0] - c[0]) * (b->cgw[0] - c[0]) + (b->cgw[2] - c[2]) * (b->cgw[2] - c[2]);
        if (d >= best) break;
        best = d;
        found = cur = nx;
    }
    return found >= 0 && found < g_geo_n ? found : b->wp;
}

static void plan_speed(Bot *b, int self) {
    AiVeh *const av = veh_sel(b);
    WalkJob *j = self >= 0 && self < g_walk_room ? g_walk_job[self] : 0;
    WalkIn now;
    WalkEnv env;
    WalkOut o;
    int taken = 0, i;
    walk_in(b, self, 0, &now);
    if (j && j->on) {
        j->on = 0;
        if (!__atomic_load_n(&j->done, __ATOMIC_ACQUIRE)) {
            g_walk_waits++;
            while (!__atomic_load_n(&j->done, __ATOMIC_ACQUIRE)) {
            }
        }
        if (!memcmp(&now, &j->in, sizeof(now))) {
            taken = 1;
            g_walk_taken++;
            o = j->out;
            g_cv_hits += j->env.hits;
            g_cv_miss += j->env.miss;
            if (av->walk_v) {
                for (i = 0; i < o.nv; i++) av->walk_v[j->nx[i]] = j->rv[i];
            }
            /* The bend summed to the aimed point, as the walk would have set it with the car's aim now. */
            for (i = 0; i < o.nv; i++) {
                if (j->nx[i] == b->aim_wp) o.lr_bend = j->bend[i];
            }
        } else {
            g_walk_again++;
        }
    }
    if (!taken || g_walk_check) {
        WalkOut o2;
        memset(&env, 0, sizeof(env));
        env.pt = now.pt;
        env.ver = now.pt_ver;
        env.cl_on = 1;
        env.cl = now.cl;
        env.check_left = g_cv_checked < 4096 ? (int)(4096 - g_cv_checked) : 0;
        if (taken) {
            /* "walkcheck": walked again, compared, nothing written. */
            static int nx2[WALK_STEPS];
            static float rv2[WALK_STEPS];
            static double bend2[WALK_STEPS];
            plan_walk(&now, &env, b->cv, b->aim_wp, 0, nx2, rv2, bend2, &o2);
            g_walk_checked++;
            if (memcmp(&o2, &o, sizeof(o)) || memcmp(nx2, j->nx, sizeof(int) * (size_t)o.nv) || memcmp(rv2, j->rv, sizeof(float) * (size_t)o.nv))
                g_walk_bad++;
        } else {
            plan_walk(&now, &env, b->cv, b->aim_wp, av->walk_v, 0, 0, 0, &o);
            g_cv_hits += env.hits;
            g_cv_miss += env.miss;
            g_cv_checked += env.checked;
            g_cv_bad += env.bad;
        }
    }
    b->h_now = o.h_now;
    b->f1 = o.f1;
    b->b_dec = o.b_dec;
    b->ob_at = o.ob_at;
    b->ob_lo = o.ob_lo;
    b->ob_hi = o.ob_hi;
    b->ob_until = o.ob_until;
    b->a_m = 1.0f;
    /* The limit's last step stays the last walked one; the braking point is kept 0.5 s from its last sight (sub_429D50:
       forgotten at a walk's start past its time, set again by the walk). */
    if (o.dl_set) b->walk_dl = o.dl;
    if (g_clock > b->brk_until) b->brk_on = 0;
    if (o.bp) {
        b->brk_on = 1;
        b->brk_until = g_clock + 0.5f;
    }
    if (o.full) {
        b->l0 = o.l0;
        b->lr_bend = o.lr_bend;
        b->bend_all = o.bend_all;
        /* The acceleration available, from the car (the loaded one) with its live C_L': at the larger of its speed and
           its expected speed of the last tick (0x5AAC), 0 at least (the waypoint step, sub_425CC0: sub_59A920 at
           max(+0x5AAC, +0x57C4), stored in +0x3E9C). Until 19 November 2026 (evening) the port took the car's speed,
           without the floor: at a corner's exit, where the expected speed runs ahead of the car, the band of the
           planner's throttle (max(a_m, 0.1) x 0.5) was wider and the throttle came to full later. */
        int aw = cg_waypoint(b);
        g_cl_live = now.cl;
        g_cl_live_on = 1;
        b->a_m = sim_fmaxf(0, accel_at(sim_fmaxf(b->rec_target, b->speed), g_kap[0][aw], aw));
        g_cl_live_on = 0;
    }
}

/* Sign damper of the smoothed margin: out of a braking phase the margin restarts from 0, then +-0.01, and
   only doubles each tick, so near the limit the pedal never jumps from full throttle to full brake. */
static float sign_damper(Bot *b, float h) {
    float p = b->h_prev;
    if (b->damp_mode == 1 && h > 0 && p <= 0) b->damp_mode = 0;
    if (b->damp_mode == 0) {
        if (h < 0 && p > 0) {
            h = 0;
        } else if (h < 0 && h < p && p > -1.0f) {
            h = p == 0 ? -0.01f : sim_fmaxf(h, 2.0f * p);
        } else if (h > 0 && p < 0) {
            h = 0;
        } else if (h > 0 && p >= 0 && p < 1.0f && h > p) {
            h = p == 0 ? 0.01f : sim_fminf(h, 2.0f * p);
        } else if (h > 0 && p > 1.0f) {
            b->damp_mode = 2;
        }
    } else if (b->damp_mode == 2) {
        if (h < 0 && p >= 0) b->damp_mode = 1;
    }
    b->h_prev = h;
    return h;
}

/* ---- Formation lap and rolling start (spec_formation, spec_drapeaux 3.4.6 and 3.5) ----
   Two files, A and B: each grid column is a file, filled by grid order; the player is in them like any car.
   Each car follows the nearest car ahead of it in its file that is still in the chain, the leader (the safety
   car, or here a virtual leader that drives its line and takes the pits) at the head. The speed is the file
   law, smoothed; the line is the grid parity line, offset 0. Before a standing start each car crosses the line,
   drives its lap and stops on its slot; a rolling start goes green from the head of the files. */
#define FORM_PLAYER PL_ID
static int g_form;                  /* 0 none, 1 formation then standing start, 2 rolling start */
static int g_arcade;                /* ArcadeSupport of the PLR (ai_set_arcade) */
static float g_form_t0, g_vf = 22.222221f, g_vp_form = 22.222221f;
static float g_park_a;              /* ~AI Grid Park Deceleration, read at each formation's start (park_speed) */
static int g_file[2][GAME_FIELD_MAX], g_file_n[2];
static float g_ts = -100.0f;        /* last re-ordering of a file */
static float g_follow_t;            /* the float of the clock at the last recomputation of who follows whom (+0x754) */
static float g_roll_d = 75.0f;      /* D, 50..100 m past the pole's rolling position */
/* The files as the race's loading made them (sub_486800 in sub_489470), before the formation (phases 0 to 2: the
   reconnaissance): every car of the field by its grid number, the cars in their garages too, each following the one
   before it, the heads the leader (-2). Nothing keeps them up before the formation (sub_48B200 calls sub_486690 in
   phase 3 only): a car the AI drives in the states 17 and 25 of the reconnaissance (the player's, handed to it) reads
   the car before it in its file wherever it stands, in its garage too (sub_423C40, sub_468500). The player is in them
   (g_fpl.file, rank, follow) without being "on" them: no queue rule, message or announcement reads them then. */
static int g_files_load;
/* The player in the files: flaps is the queue counter (crossings of the line), prog the lap distance cut at the line,
   x their position; tsec the timing sector (0 past the line, 1 past sector 1, 2 past sector 2), mark the lap-open
   mark of the order (spec_classement 3); sec1 the record's byte 0x3DD9 (sector 1 crossed in a race's formation phase,
   read by the slot's approach of the player's car under the AI). */
static struct {
    int on, follow, file, rank, flaps;
    float prog, x;
    int tsec, ev, seen, ran, mark, sec1;
    int met; /* the lines the player's car met since its last tick (ai_player_timing) */
} g_fpl;
/* The safety car (spec_safetycar 3.3): a car of its own, the bot SC_I (the rFm's SafetyCar vehicle with its own
   physics), driven by the AI controller like the field but not one of it: no scoring, no strategy, no recovery, pace 1,
   unseen by the others' traffic (only the head of the queue reads it, by the file law). Here its race-control state. */
static struct {
    int loaded, tried;          /* its car and vehicle are set up for the session; the set-up was tried */
    int on, shown, parked;      /* leading (the files read it); in the session (drawn, solid); standing at its place */
    int wait;                   /* released under a caution, waiting for the head of the queue: no line request */
    int want_pit;               /* goes in (formation, last caution lap, end) */
    int was_track;              /* on the track (state ST_TRACK) at the last tick */
    int lane_in;                /* in a lane it took from the track: only there the peel-off test runs (placed or parked
                                   in the lane, [AUX] 1, it leads out of it: Jacksonville's [AUX] 1 is 1650 m of lane
                                   before the exit) */
    int ylaps;                  /* its crossings of the line from sector 2 under a caution or in the formation */
    float s0;                   /* its lap distance when it was released, then when the caution's state 2 began */
    float a, v_prev;            /* speed change per second (the file law), speed at the last tick */
    float side_until;           /* lucky dog: the outside line until then */
    float park[3], park_yaw;    /* [AUX] 1, its place in the pits */
    int park_ok;
} g_lead;
static int g_sc_off; /* test log: what last ended its lead (1 parked home, 2 at its place, 3 peel-off, 4 green) */
static float g_sc_out_t = -1.0e9f; /* the clock of its last release (the steward's "out for 10 s", spec_drapeaux_joueur 3.4) */
static int g_pl_followable = 1;    /* the player may be followed in the files (spec_drapeaux_joueur 3.8) */
static int g_sc_body = -1;  /* safety car body (-1 not loaded) */
static char g_sc_dir[PATH_CAP], g_sc_livery[64];
/* Full-course yellow pushed by race.c, the state seen at the last tick, t* (no passing plan before it: 2 s after
   each car joins the queue), and the lap counts running since the caution. */
static int g_yel_prev, g_yel_track;
static float g_tstar = -1.0f;
static int g_pl_ystat, g_pl_passes, g_restart_head = -3, g_restart_crossed, g_ydouble;
static float g_pl_side;

/* The lap as the queue counts it: the AIW's lap_length (its wp_score distances run from 0 to it), else the length
   track.c measures. */
static float lap_len(void) {
    float L = g_aw_L > 1.0f ? g_aw_L : track_lap_length();
    return L > 1.0f ? L : 1.0f;
}

static int ent_ok(int e) {
    if (e == FORM_PLAYER) return g_player_on && g_fpl.on;
    return e >= 0 && e < g_count && g_bot[e].state != ST_GARAGE && g_bot[e].car;
}

static float ent_x(int e) { return e == FORM_PLAYER ? g_fpl.x : g_bot[e].fx; }
static float ent_prog(int e) { return e == FORM_PLAYER ? g_fpl.prog : g_bot[e].fprog; }
static float ent_v(int e) { return e == FORM_PLAYER ? g_player_prev_v : g_bot[e].speed; }
static float ent_a(int e) { return e == FORM_PLAYER ? g_player_acc : g_bot[e].acc_trend; }
/* An entity's place (the readers' point: g_pl_x, bot_point). */
static void ent_point(int e, float out[3]) {
    if (e == FORM_PLAYER) memcpy(out, g_pl_x, sizeof(g_pl_x));
    else bot_point(&g_bot[e], out);
}
static int ent_follow(int e) { return e == FORM_PLAYER ? g_fpl.follow : g_bot[e].follow; }

static float dist3(const float *a, const float *b) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* ---- Where a car is along the lap, as the formation and the caution count it (spec_safetycar 3.5) ----
   Timing sector: 0 past the line, 1 past sector 1, 2 past sector 2, moved only in that order by the SCN's timing
   triggers (a car placed on the track takes the sector of where it stands). Lap distance s: the AIW's wp_score of the
   nearer of the car's waypoint and the one before, plus the projection along the waypoints; moved by +L in sector 2 on
   a waypoint of the AIW's sector 0 and by -L in sector 0 on one of sector 2, so the lap is cut on the timing line, not
   at the AIW's start. The queue counter goes up at each crossing of the line (the caution keeps only the crossings made
   in the queue; the safety car's crossings take one off everyone's); the position is counter x L + s. Before this the
   files counted laps where the AIW starts (115 m past the line at Barcelona): the queue joined, the cycle moved on and the
   green came that much off the line. */

static float aiw_score(int w, const TrackPoint *p) {
    return (g_aw_ok && w >= 0 && w < g_aw_n) ? g_aw_score[w] : p->along;
}

static int aiw_sector(int w, const TrackPoint *p) {
    float L = lap_len(), s;
    if (g_aw_ok && w >= 0 && w < g_aw_n) return g_aw_sec[w];
    s = p->along;
    return s < L / 3.0f ? 0 : (s > 2.0f * L / 3.0f ? 2 : 1);
}

static float wrap_lap(float s) {
    float L = lap_len();
    int guard = 0;
    while (s >= L && guard++ < 8) s -= L;
    while (s < 0 && guard++ < 16) s += L;
    return s;
}

/* AIW lap distance at pos near waypoint w (raw, 0..L), and the AIW sector of the waypoint used. */
static float lap_s(int w, const float pos[3], int *sec) {
    TrackPoint p, q, a, c;
    float dx, dz, l, s;
    if (sec) *sec = 0;
    if (w < 0 || !wp_line(w, &p)) return 0;
    if (p.prev >= 0 && p.prev != w && wp_line(p.prev, &q)) {
        float d0 = (pos[0] - p.x) * (pos[0] - p.x) + (pos[2] - p.z) * (pos[2] - p.z);
        float d1 = (pos[0] - q.x) * (pos[0] - q.x) + (pos[2] - q.z) * (pos[2] - q.z);
        if (d1 < d0) {
            w = p.prev;
            p = q;
        }
    }
    a = p;
    c = p;
    if (p.prev >= 0) wp_line(p.prev, &a);
    if (p.next >= 0) wp_line(p.next, &c);
    dx = c.x - a.x;
    dz = c.z - a.z;
    l = sqrtf(dx * dx + dz * dz);
    s = aiw_score(w, &p);
    if (l > 1.0e-3f) s += ((pos[0] - p.x) * dx + (pos[2] - p.z) * dz) / l;
    if (sec) {
        /* Past the AIW's start from its last point the car is in sector 0, short of it from the first in sector 2. */
        float L = lap_len();
        *sec = s >= L ? 0 : (s < 0 ? 2 : aiw_sector(w, &p));
    }
    return wrap_lap(s);
}

/* A bot's lap distance at its place (bot_point), from its waypoint. */
static float bot_lap_s(const Bot *b, int *sec) {
    float p[3];
    bot_point(b, p);
    return lap_s(b->wp, p, sec);
}

/* The AIW lap distance of the timing line and of the two sector lines, where each trigger cuts the main line (the test
   log reports them). */
static void lines_find(void) {
    int n = track_line_count(), i;
    g_tline_s[0] = g_tline_s[1] = g_tline_s[2] = -1.0f;
    for (i = 0; i < n; i++) {
        TrackPoint p, q;
        float a[3], b[3];
        int bits;
        if (!wp_line(i, &p) || p.branch != 0 || p.next < 0 || !wp_line(p.next, &q)) continue;
        a[0] = p.x;
        a[1] = p.y + 0.5f;
        a[2] = p.z;
        b[0] = q.x;
        b[1] = q.y + 0.5f;
        b[2] = q.z;
        bits = track_triggers(a, b);
        if (!bits) continue;
        {
            float s = wrap_lap(aiw_score(i, &p) + 0.5f * sqrtf((q.x - p.x) * (q.x - p.x) + (q.z - p.z) * (q.z - p.z)));
            if ((bits & TRIGGER_FINISH) && g_tline_s[0] < 0) g_tline_s[0] = s;
            if ((bits & TRIGGER_SECTOR1) && g_tline_s[1] < 0) g_tline_s[1] = s;
            if ((bits & TRIGGER_SECTOR2) && g_tline_s[2] < 0) g_tline_s[2] = s;
        }
    }
}

/* Lap distance cut on the timing line. */
static float s_cut(float s, int tsec, int aiw_sec) {
    float L = lap_len();
    if (tsec == 2 && aiw_sec == 0) return s + L;
    if (tsec == 0 && aiw_sec == 2) return s - L;
    return s;
}

/* The scoring distance the order reads (spec_classement 1.3, sub_4840F0 as a landmark): the same cases held instead of
   moved, L in sector 2 on a waypoint of the AIW's sector 0, 0 in sector 0 on one of its sector 2. Cars on slots before
   the line are thus all at 0 until they cross it, and keep their grid order. */
static float s_hold(float s, int tsec, int aiw_sec) {
    if (tsec == 2 && aiw_sec == 0) return lap_len();
    if (tsec == 0 && aiw_sec == 2) return 0;
    return s;
}

/* The timing triggers crossed between two poses move the sector on, in order (a crossing out of order is ignored);
   1 when the line was crossed from sector 2. Outside the formation, the lap-open mark goes to 1 at sector 1 and to 2
   at the line (spec_classement 3). */
static int sector_step(int *tsec, int *mark, int bits) {
    int open = mark && !g_form;
    if ((bits & TRIGGER_SECTOR1) && *tsec == 0) {
        *tsec = 1;
        if (open && *mark == 0) *mark = 1;
    }
    if ((bits & TRIGGER_SECTOR2) && *tsec == 1) *tsec = 2;
    if ((bits & TRIGGER_FINISH) && *tsec == 2) {
        *tsec = 0;
        if (open) *mark = 2;
        return 1;
    }
    return 0;
}

/* A bot's distance and position from s and the AIW sector, and what the order reads, held once it has retired. */
static void bot_place(Bot *b, float s, int sec) {
    b->fprog = s_cut(s, b->tsec, sec);
    b->fx = (float)b->flaps * lap_len() + b->fprog;
    if (!b->retired) {
        b->stsec = b->tsec;
        b->sdist = s_hold(s, b->tsec, sec);
    }
}

/* A bot (or the safety car) placed for a session or a formation: timing sector 0, as every car starts a session (a car
   on a grid slot behind the line does not count its first crossing: it is then a lap short of nothing, its distance cut
   to s - L, behind the cars past the line); its distance and position. */
static void bot_line_init(Bot *b) {
    int sec;
    float s = bot_lap_s(b, &sec);
    b->tsec = 0;
    bot_place(b, s, sec);
}

/* After a bot's step: sectors from the triggers it crossed, its distance and position; returns 1 on a crossing of
   the line. */
static int bot_line(Bot *b) {
    int sec, t0 = b->tsec, ev = sector_step(&b->tsec, &b->mark, b->trig_met);
    if (g_lane_log && b->tsec != t0) {
        char d[16];
        snprintf(d, sizeof(d), "point=%d", b->tsec);
        lane_note(b, "timing", d);
    }
    float s = bot_lap_s(b, &sec);
    bot_place(b, s, sec);
    return ev;
}

/* A standing start (spec_classement 3, sub_484560 as a landmark): once the lights are set, every car's lap starts at
   the green, in timing sector 0 with the lap-open mark at 2. A car on a slot before the line is then s - L, its
   crossing from the slot is no line event (the line needs sector 2), and the order keeps the grid until each car is
   past the line. Before 12 November (night) a car back on a slot before the line after the formation kept sector 2:
   its s was near L and it led the order from there. */
/* A race's placings at the formation's and the lights' phases (sub_464AE0 -> sub_47FA60 for every vehicle of the list,
   spec_controle_ia 13.4): in a race at the phases 3 and 4 each car's starter is started at once (sub_595480 with 1): an
   engine of the AI's type under its idle is at its idle, the field's and the player's car the AI drives (its object);
   the player's own car is race.c's (sub_56BDD0 with 1). The real game's race 043: the player's car handed to the AI on
   the grid walk with its engine stopped runs at its idle (4,037.5 rpm) from the lights' phase on. Until 27 November 2026
   the port left that engine stopped through the lights: its own starter ran it 1.2 s after the green. */
void ai_engines_start(void) {
    int i;
    /* The live car kept as it is now (the player's, or its copy when the AI drives it), put back below. */
    if (g_pl_ai && g_bot[PL_ID].car) phys_state_save(g_bot[PL_ID].car);
    else if (g_hold) phys_state_save(g_hold);
    for (i = -1; i < g_count; i++) {
        Bot *b = i < 0 ? &g_bot[PL_ID] : &g_bot[i];
        if ((i < 0 && !g_pl_ai) || !b->car) continue;
        phys_state_load(b->car);
        phys_ai_engine_now();
        capture(b);
    }
    /* The loaded car: the player's, or its copy when the AI drives it. */
    if (g_pl_ai && g_bot[PL_ID].car) phys_state_load(g_bot[PL_ID].car);
    else if (g_hold) phys_state_load(g_hold);
}

void ai_lights(void) {
    int i;
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        b->mark = 2;
        bot_line_init(b);
    }
    g_fpl.tsec = 0;
    g_fpl.mark = 2;
    /* The phase's placing (sub_47FA60 -> sub_4304B0 for every car): the blips' clocks at 0, a part begins at the car's
       first tick of the phase (grid_throttle). */
    for (i = -1; i < g_count; i++) {
        Bot *b = i < 0 ? &g_bot[PL_ID] : &g_bot[i];
        b->blip_t0 = b->blip_end = 0;
    }
}

/* The player's car while it is driven, in the pit lane too (ai_player_timing): the timing triggers time every car,
   the lane included. The lines are met by the car's collision passes (met: race.c's phys_trigger_take, or the AI's
   passes of the player's car, ai_player_trig_take); the lap distances and the queue's view are measured at the car's
   place (g_pl_tx: the 40 Hz object's position, sub_595A30, sub_595920). */
static float g_pl_tx[3];
static int g_pl_timed, g_pl_trig;
static double g_pl_cross[TRIGGER_N];

void ai_player_timing(const float pos[3], const float place[3], int met) {
    g_pl_timed = pos != 0;
    if (pos) memcpy(g_pl_tx, place ? place : pos, sizeof(g_pl_tx));
    if (pos) g_fpl.met |= met;
}

/* The human player's place while he drives (g_pl_tx, the pit lane included): 0 when he does not drive. */
static int pl_place(float out[3]) {
    if (!g_pl_timed) return 0;
    memcpy(out, g_pl_tx, sizeof(g_pl_tx));
    return 1;
}

/* The lines the AI's passes of the player's car met since the last call (then cleared). */
int ai_player_trig_take(double *cross) {
    int b = g_pl_trig;
    if (cross) memcpy(cross, g_pl_cross, sizeof(g_pl_cross));
    g_pl_trig = 0;
    return b;
}

/* The player, once per tick from their pose. */
static int player_line(void) {
    int w = nearest_branch(g_pl_tx[0], g_pl_tx[2], -1), sec, ev = 0;
    float s;
    if (w < 0) return 0;
    s = lap_s(w, g_pl_tx, &sec);
    if (!g_fpl.seen) {
        g_fpl.seen = 1;
        g_fpl.tsec = 0;
    } else {
        int bits = g_fpl.met;
        ev = sector_step(&g_fpl.tsec, &g_fpl.mark, bits);
        if ((bits & TRIGGER_SECTOR1) && g_race.race && g_race.phase == 3) g_fpl.sec1 = 1;
    }
    g_fpl.met = 0;
    g_fpl.prog = s_cut(s, g_fpl.tsec, sec);
    g_fpl.x = (float)g_fpl.flaps * lap_len() + g_fpl.prog;
    return ev;
}

/* The car one rank up in the other file. */
static int form_partner(int file, int rank) {
    int o = 1 - file;
    return rank >= 0 && rank < g_file_n[o] ? g_file[o][rank] : -1;
}

/* A car's index in a file (-2 not in it; sub_481C80), and its place in the queue's order: its index in the second
   file when it is there, else in the first (sub_482360). */
static int file_index(int e, int f) {
    int k;
    for (k = 0; k < g_file_n[f]; k++) {
        if (g_file[f][k] == e) return k;
    }
    return -2;
}

static int queue_index(int e) {
    int k = file_index(e, 1);
    return k >= 0 ? k : file_index(e, 0);
}

/* The safety car (spec_safetycar 3.3, 3.4). A car of its own: the rFm's SafetyCar (else the player's vehicle), its own
   physics and tables, planted like an AI car and driven by the same controller, steering, pedals and gearbox, on the
   line 12 (the inside line + 1.75 m, or the dry line with ultracarefulyellow). Not one of the field: no scoring, no
   strategy, no recovery, pace 1, unseen by the others' traffic (the head of the queue reads it by the file law); its
   line speed is Vf (B never above it), with a floor of 0.9 Vp while it wants the pits; it ignores the pit-exit light.
   It parks on [AUX] 1 and stays in the session there (drawn and, with Safety Car Collidable, solid as an immovable
   car: a car that hits it takes the whole impulse, it takes none), leaves under a caution when the leader is between
   SafetyCarReleaseDist (0.85, 0.95) of its lap, posed on the line 12 and waiting for the head of the queue (no line
   request until the head is within -50..30 m), goes in at the last caution lap, and stops leading where it enters the
   lane unless the lane point is linked to the main line and 2 v short of the end of the lap. Before 12 November (afternoon)
   it was a kinematic point (no physics, no contact) on a line 4 m off at Brianza_JR (track.c reads locked lines from
   wp_pos). */
/* The main point that opens onto the lane line: its pit branch leads back to the main loop (a stall or garage
   stub that ends in itself is not the lane). -1 when none. */
static int g_lane_in = -2;
static int lane_entry(void) {
    int i, n = track_line_count();
    if (g_lane_in != -2) return g_lane_in;
    g_lane_in = -1;
    for (i = 0; i < n && g_lane_in < 0; i++) {
        TrackPoint p, q;
        int w, guard = 0;
        /* pit_to is the branch the point opens onto in the AIW itself (WP_PTRS, third value, read by track.c since
           12 November, evening). Before, track.c took any branch point whose previous point was on the main line (at
           Jacksonville the garage paths gave point 0 a lane) and this test read the third value again to filter it. */
        if (!wp_line(i, &p) || p.branch != 0 || p.pit_to < 0) continue;
        for (w = p.pit_to; w >= 0 && guard++ < n && wp_line(w, &q); w = q.next) {
            if (q.branch == 0) {
                g_lane_in = i;
                break;
            }
            if (q.next == w) break;
        }
    }
    return g_lane_in;
}

static Bot *sc_bot(void) {
    return &g_bot[SC_I];
}

static int sc_is_on(void) {
    return g_lead.on;
}


/* Its place in the pits: the lane point nearest [AUX] 1, on the lane from the entry (not a stall stub); without
   [AUX] 1 the last lane point before the lane rejoins the track. */
static int lead_park_wp(void) {
    float bd = 1.0e12f;
    int n = track_line_count(), w = -1, best = -1, last = -1, guard = 0, in = lane_entry();
    TrackPoint p, q;
    if (in >= 0 && wp_line(in, &p)) w = p.pit_to;
    while (w >= 0 && guard++ < n && wp_line(w, &p) && p.branch != 0) {
        if (g_lead.park_ok) {
            float d = (p.x - g_lead.park[0]) * (p.x - g_lead.park[0]) + (p.z - g_lead.park[2]) * (p.z - g_lead.park[2]);
            if (d < bd) {
                bd = d;
                best = w;
            }
        }
        if (p.next >= 0 && wp_line(p.next, &q) && q.branch != 0) last = w;
        if (p.next == w) break;
        w = p.next;
    }
    return best >= 0 ? best : last;
}

/* The nearest point of one branch to pos, by the 3D distance to its line point; when pos is already past it along the
   point's direction (the line to the next point), the point after it (sub_41B170 as a landmark). -1: none. */
static int near_on(const float pos[3], int branch) {
    int i, n = track_line_count(), best = -1;
    float bd = 1.0e30f;
    TrackPoint p, q;
    for (i = 0; i < n; i++) {
        float dx, dy, dz, d;
        if (!wp_line(i, &p) || p.branch != branch) continue;
        dx = pos[0] - p.x;
        dy = pos[1] - p.y;
        dz = pos[2] - p.z;
        d = dx * dx + dy * dy + dz * dz;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    if (best >= 0 && wp_line(best, &p) && p.next >= 0 && p.next != best && wp_line(p.next, &q) &&
        (p.x - pos[0]) * (q.x - p.x) + (p.z - pos[2]) * (q.z - p.z) < 0)
        return p.next;
    return best;
}

/* How far pos is outside a point's road (sub_4322E0 with its flag set, spec_ai_physics 10): the side overshoot against
   wp_width, the overshoot past each neighbour's half-way (0.51 of the way), joined as a distance when both are out,
   the height off the point's plane minus 3 m when larger; 50 when a neighbour sits on the point. */
static float road_out(const TrackPoint *p, const float pos[3]) {
    float c[3], d[3], lat, e, a = -1.0e30f, o, v;
    int k;
    wp_center(p, c);
    d[0] = pos[0] - c[0];
    d[1] = pos[1] - c[1];
    d[2] = pos[2] - c[2];
    lat = d[0] * p->px + d[1] * p->py + d[2] * p->pz;
    e = lat >= 0 ? lat - p->width_r : -(lat + p->width_l);
    for (k = 0; k < 2; k++) {
        TrackPoint q;
        float qc[3], u[3], len, s;
        if (!wp_line(k ? p->prev : p->next, &q)) continue;
        wp_center(&q, qc);
        u[0] = qc[0] - c[0];
        u[1] = qc[1] - c[1];
        u[2] = qc[2] - c[2];
        len = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        if (len == 0) return 50.0f;
        s = (d[0] * u[0] + d[1] * u[1] + d[2] * u[2]) / len - 0.51f * len;
        if (s > a) a = s;
    }
    o = a > e ? a : e;
    if (a > 0 && e > 0) o = sqrtf(e * e + a * a);
    v = fabsf(d[0] * p->nx + d[1] * p->ny + d[2] * p->nz) - 3.0f;
    return v > o ? v : o;
}

/* In the pits, as the AI reset finds a car's place (sub_42D560, sub_41AEE0 as landmarks, spec_ai_physics 10): among
   the points of the main line and the first pit lane (and the second with pitlanes 2 or more), in the table's order,
   the nearest P by wp_pos with the height counted four times; while the least overshoot o* found is above 0, each
   point nearer than o* + 30 m is weighed by road_out and the least (the last of equals) kept as C. P when pos is on
   P's road (its overshoot below 0), else C. The car is in the pits when that point is of branch 1 and not linked to
   the main line. Until 16 November 2026 (evening) the port took P alone. */
static int pits_at(const float pos[3]) {
    int i, n = track_line_count(), best = -1, cand = -1;
    float bd = 1.0e30f, bo = 1.0e9f, reach = 3.4028235e38f, c[3];
    TrackPoint p, l;
    for (i = 0; i < n; i++) {
        float dx, dy, dz, d;
        int ok;
        if (!wp_line(i, &p)) continue;
        ok = p.branch == 0 || p.branch == 1 || (p.branch == 2 && g_aw_pitlanes > 1);
        wp_center(&p, c);
        dx = pos[0] - c[0];
        dy = 4.0f * (pos[1] - c[1]);
        dz = pos[2] - c[2];
        d = dx * dx + dy * dy + dz * dz;
        if (d < bd) {
            if (!ok) continue;
            bd = d;
            best = i;
        }
        if (bo > 0 && d < reach) {
            float o = road_out(&p, pos);
            if (o <= bo && ok) {
                cand = i;
                bo = o;
                reach = (o + 30.0f) * (o + 30.0f);
            }
        }
    }
    if (best >= 0 && wp_line(best, &p) && !(road_out(&p, pos) < 0)) best = cand;
    if (best < 0 || !wp_line(best, &p) || p.branch != 1) return 0;
    return !(p.link >= 0 && wp_line(p.link, &l) && l.branch == 0);
}

/* Once per session: the car of the rFm's SafetyCar (its vehicle, body and paint). 0 without one. */
static int sc_setup(void) {
    char path[PATH_CAP];
    Bot *b = sc_bot();
    if (g_lead.loaded) return 1;
    if (!apps_safety_car(path, sizeof(path), g_sc_dir, sizeof(g_sc_dir), g_sc_livery, sizeof(g_sc_livery))) return 0;
    if (g_sc_body < 0) g_sc_body = spin_load_body(path);
    if (!g_bytes || !g_scratch) return 0;
    free(b->car);
    bot_wipe(b);
    str_copy(b->veh_file, sizeof(b->veh_file), path);
    str_copy(b->name, sizeof(b->name), "Safety Car");
    b->body = g_sc_body;
    b->veh = veh_for(path, g_sc_body);
    b->pace = b->pace_now = 1.0f;
    b->aggr = 1.0f;
    b->min_skill = 1.0f;
    b->plan_ready = 1;
    b->done = 1;
    b->thr_cap = 1.0f;
    b->wob_per = 2.0f + (float)(game_rand() % 8);
    b->wob_amp = 0.1f + 0.01f * (float)(game_rand() % 90);
    b->front_z = spin_front_z(b->body);
    b->stop_wp = -1;
    b->stall_g = b->stall_lk = -1;
    b->stall_turn = 0;
    b->wp = -1;
    b->line = 12;
    g_lead.park_ok = track_aux(1, g_lead.park, &g_lead.park_yaw);
    g_lead.loaded = 1;
    return 1;
}

/* The safety car stopped at pos / yaw: a new car of its vehicle there, on the waypoint ahead on its branch (branch, or
   -1 the nearest), full tank. parked: standing at its place. The live car (the player's) is kept. */
static void sc_place(const float pos[3], float yaw, int parked, int branch) {
    Bot *b = sc_bot();
    AiVeh *was = AV;
    PerfT *was_pt = PT;
    void *keep;
    if (!g_lead.loaded) return;
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    memcpy(b->pos, pos, sizeof(b->pos));
    b->yaw = yaw;
    yaw_rot(yaw, b->rot);
    spin_use_body(b->body);
    plant(b);
    spin_use_body(0);
    b->fuel_target = veh_of(b)->cap;
    b->need_fuel = 1;
    b->branch = branch >= 0 ? branch : branch_near(pos[0], pos[2]);
    b->wp = ahead_of(b, b->branch);
    if (b->wp < 0) b->wp = nearest_any(pos[0], pos[2]);
    b->state = parked ? ST_GARAGE : (b->branch == 0 ? ST_TRACK : ST_PIT);
    b->lane_out = 0;
    b->outbound = b->branch != 0;
    b->to_box = b->want_pit = 0;
    b->leaving = 0;
    b->exit_phase = 0;
    b->force_on = b->stall_brake = 0;
    b->lat_set = 0;
    b->pass_w0 = -1;
    b->fade_w = 0;
    b->off1 = b->off2 = 0;
    b->rec = REC_NONE;
    b->flaps = 0;
    b->retired = 0;
    b->check_next = 0;
    if (g_lead.park_ok) {
        memcpy(b->stall, g_lead.park, sizeof(b->stall));
        b->stall_yaw = g_lead.park_yaw;
    } else {
        memcpy(b->stall, pos, sizeof(b->stall));
        b->stall_yaw = yaw;
    }
    b->stop_wp = lead_park_wp();
    /* Its place of [AUX] 1 is its stop point, slowed for as a stall's link (the port's reading of its parking). */
    b->stall_g = -1;
    b->stall_lk = b->stop_wp;
    b->stall_turn = 0;
    bot_line_init(b);
    g_lead.parked = parked;
    g_lead.shown = 1;
    g_lead.was_track = 0;
    g_lead.lane_in = 0;
    g_lead.v_prev = 0;
    g_lead.a = 0;
    phys_state_load(keep);
    free(keep);
    AV = was;
    PT = was_pt;
}

/* Parked on [AUX] 1 for the session (a race), before anything calls it out. */
static void sc_park_home(void) {
    float pos[3], yaw;
    if (!sc_setup()) return;
    if (g_lead.park_ok) {
        sc_place(g_lead.park, g_lead.park_yaw, 1, -1);
    } else {
        /* No [AUX] 1: at the end of the lane. */
        int w = lead_park_wp();
        TrackPoint p;
        if (w < 0 || !wp_line(w, &p)) return;
        pos[0] = p.x;
        pos[1] = p.y;
        pos[2] = p.z;
        yaw = track_heading(&p);
        sc_place(pos, yaw, 1, p.branch);
    }
    if (g_lead.on) g_sc_off = 1;
    g_lead.on = 0;
    g_lead.want_pit = 0;
}

/* Activated (spec_safetycar 3.3.4, 3.3.5): leading, its caution laps from 0, its sector 0, its lap distance s0.
   Under a caution: waiting for the head and posed on the line 12 at once. In the formation: the line 12 with a 5 s fade
   from the parity line of its grid number (104), and the pits wanted from the first moment. */
static void sc_activate(int formation, int pole_side) {
    Bot *b = sc_bot();
    int sec, br, w;
    if (!g_lead.shown) return;
    /* Its waypoints are dropped and found again from where it stands (spec_safetycar 3.3.4): the release starts it out
       of the pits, on the nearest point of the pit lane, branch 1 (sub_427C50); in the formation the phase's AI reset
       that follows keeps the lane only if the car is in the pits, else the nearest point of the main line (sub_42D560).
       Before 15 November it kept the point sc_place took on the nearest branch: on Orchard Lake's [AUX] 1, behind the
       first pit stall, that was the stall's stub (a point whose next is itself), and the safety car stood there for
       good, leading: the field stopped behind it and the green never came. */
    br = (!formation || pits_at(b->pos)) ? 1 : 0;
    w = near_on(b->pos, br);
    if (w >= 0) {
        float s;
        b->branch = br;
        b->wp = w;
        b->pass_w0 = -1;
        if (b->state != ST_GARAGE) {
            b->state = br == 0 ? ST_TRACK : ST_PIT;
            b->lane_out = 0;
            b->outbound = br != 0;
        }
        /* Its place along the lap from that point (its timing sector kept). */
        s = bot_lap_s(b, &sec);
        bot_place(b, s, sec);
    }
    g_lead.on = 1;
    g_lead.parked = 0;
    g_lead.ylaps = 0;
    g_lead.side_until = 0;
    g_sc_out_t = g_clock;
    g_lead.want_pit = formation;
    g_lead.wait = !formation;
    /* Its timing sector: 0 for the formation, as every car; under a caution it keeps the 1 set when the caution came
       out (then moved on by the triggers): a car released past sector 2 is not taken for one a lap behind. */
    if (formation) b->tsec = 0;
    g_lead.s0 = bot_lap_s(b, &sec);
    if (b->state == ST_GARAGE) {
        b->state = b->branch == 0 ? ST_TRACK : ST_PIT;
        b->lane_out = 0;
        b->outbound = b->branch != 0;
        b->place_t = g_clock;
    }
    b->off1 = b->off2 = 0;
    b->fade_w = 0;
    b->line = formation ? parity_line(104, pole_side) : 12;
    b->want_pit = 0;
    b->to_box = 0;
}

/* At its place: posed exactly on [AUX] 1, stopped, parked for the rest of the session (until called out again). */
static void sc_arrive(Bot *b) {
    b->state = ST_GARAGE;
    b->speed = 0;
    b->to_box = 0;
    b->want_pit = 0;
    b->stall_brake = 0;
    b->force_on = 0;
    if (g_lead.park_ok) {
        float from[3];
        memcpy(from, b->pos, sizeof(from));
        b->yaw = g_lead.park_yaw;
        yaw_rot(b->yaw, b->rot);
        phys_place_aiw(g_lead.park, b->yaw, b->front_z);
        phys_halt();
        phys_pose(b->pos, b->rot);
        ai_reloc_note(-2, "sc-park", from, b->pos, 0);
    } else {
        phys_halt();
    }
    g_lead.parked = 1;
    if (g_lead.on) g_sc_off = 2;
    g_lead.on = 0;
    g_lead.want_pit = 0;
}

/* Each tick before its controller: the line (12, the lucky dog's 9 for 2 s, nothing while waiting), the pit request,
   and the peel-off when it enters the lane from the track. */
static void sc_control(Bot *b, float clock) {
    TrackPoint p;
    int on_main = b->wp >= 0 && wp_line(b->wp, &p) && p.branch == 0;
    if (g_lead.on && on_main && b->state == ST_TRACK && !g_lead.wait) {
        int want = clock < g_lead.side_until ? 9 : 12;
        if (b->line != want && (b->fade_w <= 0 || want == 9)) line_request(b, want, 0.005f);
    }
    b->want_pit = g_lead.want_pit;
    {
        /* "In the lane" is its pit state, not the nearest waypoint: on the track beside a lane that runs along the
           main line (Jacksonville), the nearest point can be a lane point. */
        int lane = b->state == ST_PIT;
        if (!lane) g_lead.lane_in = 0;
        else if (g_lead.was_track) g_lead.lane_in = 1;
        g_lead.was_track = b->state == ST_TRACK;
        if (g_lead.on && lane && g_lead.lane_in && b->wp >= 0 && wp_line(b->wp, &p) && p.branch != 0) {
            /* In the lane from the track: it keeps leading only on a lane point linked to the main line, 2 v short of
               the end of the lap; tested at each tick there (spec_formation 3.4.6). */
            float L = lap_len();
            if (!(p.link >= 0 && aiw_score(b->wp, &p) + 2.0f * b->speed <= L)) {
                g_lead.on = 0;
                g_sc_off = 3;
            }
        }
    }
}

/* Who follows whom, each second: the chain is intact from the leader while each car is at most 10 m ahead of
   and 80 m behind the one before; a car more than 40 m ahead of the one it follows (the head: of the leader)
   has "passed". A car follows the nearest car up its file that is not passed, still racing, and either at
   most 12 m behind it (30 m for the one it already follows) or in the intact chain; else the leader. */
static void form_follow(double clock) {
    int f, k, j;
    for (f = 0; f < 2; f++) {
        int n = g_file_n[f], intact[n + 1], passed[n + 1];
        float prev_x = g_lead.on ? sc_bot()->fx : 0;
        int chain = 1;
        for (k = 0; k < n; k++) {
            int e = g_file[f][k], fol;
            float x = ent_ok(e) ? ent_x(e) : -1.0e9f, gap;
            if (k == 0 && !g_lead.on) {
                intact[k] = chain;
            } else {
                gap = prev_x - x;
                if (gap < -10.0f || gap > 80.0f) chain = 0;
                intact[k] = chain;
            }
            prev_x = x;
            fol = ent_follow(e);
            if (k == 0) passed[k] = g_lead.on && x > sc_bot()->fx + 40.0f;
            else passed[k] = fol >= 0 && ent_ok(fol) && x > ent_x(fol) + 40.0f;
        }
        for (k = 0; k < n; k++) {
            int e = g_file[f][k], cur = ent_follow(e), pick = -2;
            float x;
            if (!ent_ok(e)) continue;
            x = ent_x(e);
            for (j = k - 1; j >= 0; j--) {
                int c = g_file[f][j];
                float lim = c == cur ? 30.0f : 12.0f;
                /* A player out of place (too far ahead, or dropping back) is no car to follow (sub_481D70). */
                if (!ent_ok(c) || passed[j] || (c == FORM_PLAYER && !g_pl_followable)) continue;
                if (ent_x(c) - x >= -lim || intact[j]) {
                    pick = c;
                    break;
                }
            }
            if (pick != cur) {
                if (pick >= 0 && ent_x(pick) - 1.0f < x) g_ts = clock;
                if (e == FORM_PLAYER) g_fpl.follow = pick;
                else g_bot[e].follow = pick;
            }
        }
    }
}

/* File law: behind car L (speed V_L, anticipated change a_L): V_L' = V_L + 2 a_L when a_L > 0, else V_L + a_L;
   closing in, V_L' + 0.4 (d - (length + 2 + 2 (V - V_L'))), else V_L' + 0.2 (d - (length + 2)); the same on the
   car the row partner follows (3D distance + 3 m); at most 2 Vf. The head goes on the leader (about 20 m
   behind it, at its speed) or, without one, at Vf in the formation's phase before a standing start (sub_423C40: type 1
   and phase 3 only) and 2 Vf otherwise (a rolling formation, the reconnaissance's states 17 and 25). Floor 5 m/s; the
   output climbs by S per tick, drops to the target at once below o - 0.1, else by 0.1. */
static float law_on(const Bot *b, int lead_e, float extra, int use3d) {
    AiVeh *const AV = veh_sel(b);
    float V = b->speed, VL = ent_v(lead_e), aL = ent_a(lead_e), VLt = aL > 0 ? VL + 2.0f * aL : VL + aL;
    float d = ent_x(lead_e) - b->fx;
    TrackPoint here;
    int main_loop = b->wp >= 0 && wp_line(b->wp, &here) && here.branch == 0;
    float pl[3], pb[3];
    ent_point(lead_e, pl);
    bot_point(b, pb);
    if (use3d) {
        if (!main_loop || d < 50.0f) d = dist3(pl, pb) + extra;
    } else if ((d >= 0 && d < 50.0f) || !main_loop) {
        d = dist3(pl, pb);
    }
    if (VLt <= V) return VLt + 0.4f * (d - (AV->len + 2.0f + 2.0f * (V - VLt)));
    return VLt + 0.2f * (d - (AV->len + 2.0f));
}

/* A car the file law may read: in the formation and the caution the files are kept up each second (sub_486690: a car
   in its garage or out of the race is followed by nobody, ent_ok); the files of the race's loading are not (before the
   formation, sub_48B200): the law reads the car before it wherever it stands, its garage too (sub_423C40 reads the
   file's car with no test; sub_468500 drops the gap only for a remote car gone 0.8 s). */
static int law_ok(int e) {
    if (!g_files_load) return ent_ok(e);
    if (e == FORM_PLAYER) return g_player_on;
    return e >= 0 && e < g_count && g_bot[e].car;
}

static float file_speed(Bot *b) {
    float c, S, o, hard = 1.0e9f;
    int fl = b->follow;
    if (fl >= 0 && law_ok(fl)) {
        float VL = ent_v(fl), aL = ent_a(fl), VLt = aL > 0 ? VL + 2.0f * aL : VL + aL;
        int pe = form_partner(b->ffile, b->frank);
        c = law_on(b, fl, 0, 0);
        if (pe >= 0 && law_ok(pe)) {
            int pf = ent_follow(pe);
            if (pf >= 0 && pf != (int)(b - g_bot) && law_ok(pf)) c = sim_fminf(c, law_on(b, pf, 3.0f, 1));
        }
        if (c > 2.0f * g_vf) c = 2.0f * g_vf;
        S = 0.005f * VLt + (aL > 0 ? aL : 0.1f);
    } else {
        float vref, g;
        if (g_lead.on) {
            float vx = 0, vz = 0;
            vref = fabsf(sc_bot()->speed + 0.4f * g_lead.a);
            (void)vx;
            (void)vz;
            g = sc_bot()->fx - b->fx;
            if (fabsf(g) < 20.0f) {
                float fx, fz;
                heading_fwd(b->yaw, &fx, &fz);
                g = (sc_bot()->pos[0] - b->pos[0]) * fx + (sc_bot()->pos[2] - b->pos[2]) * fz;
            }
        } else {
            int pe = form_partner(b->ffile, b->frank);
            TrackPoint here;
            vref = 2.0f * g_vf;
            g = 50.0f;
            if (pe >= 0 && law_ok(pe) && b->wp >= 0 && wp_line(b->wp, &here) && here.branch == 0) {
                float L = lap_len(), sh = ent_prog(pe) - b->fprog;
                while (sh > 0.5f * L) sh -= L;
                while (sh < -0.5f * L) sh += L;
                if (sh + 15.0f < g) g = sh + 15.0f;
            }
        }
        if (g_form == 1) c = sim_fminf(vref + 0.2f * (g - 10.0f), g_vf);
        else c = sim_fminf(vref + 0.2f * (g - 10.0f), g_lead.on ? g_vf + g - 20.0f : 2.0f * g_vf);
        if (g < 20.0f) hard = vref - 4.0f + 0.1f * sim_fmaxf(g, 0);
        if (c > hard) c = hard;
        S = 0.1f;
    }
    if (c < 5.0f) c = 5.0f;
    o = b->fout;
    if (c > o + S) o += S;
    else if (c <= o - 0.1f) o = c;
    else o -= 0.1f;
    if (o < 0) o = 0;
    b->fout = o;
    o += 2.0f * sim_fmaxf(0, b->fboost - g_clock);
    return o < hard ? o : hard;
}

/* Grid parity line: odd grid numbers on the outside line (9) and even on the inside (7), the other way round
   when the fourth slot's column is on the other side of the pole's (slots 1, 3, 4). */
static int parity_line(int grid, int pole_side) {
    int odd = grid % 2 == 1;
    return (odd != (pole_side != 0)) ? 9 : 7;
}

static void slot_pose(const Bot *b, float pos[3], float *yaw) {
    if (b->grid <= 0 || !track_grid(b->grid - 1, pos, yaw)) {
        memcpy(pos, b->pos, sizeof(float) * 3);
        *yaw = b->yaw;
    }
}

/* Lined up: under 1 m/s, within 2 m of the slot, at most 1.375 m past it, heading within 0.85. A car on the port's way
   to a slot without its branch (park_speed) is lined up once set on its slot: its profile stops it there about a
   second after it is within those bounds, and the lights' placing would stop it at once, still rolling. */
static int slot_aligned(const Bot *b) {
    float pos[3], yaw, ref[2], fx, fz, dx, dz, along, cl, dot;
    if (b->state == ST_GARAGE || b->grid <= 0 || !track_grid(b->grid - 1, pos, &yaw)) return 1;
    if (b->slot_armed && !b->slot_stub && g_park_a > 0 && b->state != ST_GRID) return 0;
    bot_ref(b, ref);
    fx = -sim_sinf(yaw);
    fz = -sim_cosf(yaw);
    dx = ref[0] - pos[0];
    dz = ref[1] - pos[2];
    along = dx * fx + dz * fz;
    cl = sqrtf(b->rot[6] * b->rot[6] + b->rot[8] * b->rot[8]);
    dot = cl > 1.0e-4f ? (-b->rot[6] * fx - b->rot[8] * fz) / cl : 0;
    return b->speed <= 1.0f && dx * dx + dz * dz <= 4.0f && along <= 1.375f && dot >= 0.85f;
}

/* Back onto the grid slot, stopped. */
static void put_on_slot(Bot *b) {
    float pos[3], yaw, from[3];
    if (!b->car || b->grid <= 0 || !track_grid(b->grid - 1, pos, &yaw)) return;
    memcpy(from, b->pos, sizeof(from));
    phys_state_load(b->car);
    b->yaw = yaw;
    yaw_rot(b->yaw, b->rot);
    phys_place_aiw(pos, yaw, b->front_z);
    phys_halt();
    capture(b);
    b->place_t = g_clock;
    ai_reloc_note(bot_who(b), "grid-slot", from, b->pos, 0);
}

/* The waypoint of a car's grid slot, the one a formation stop aims at (0x57BC, sub_41B270): the last waypoint of the
   AIW's branch grid number + pitlanes, the slot's one-point branch, hung from a point of the main loop (its third
   pointer) and its own next (sub_41ACB0); stub 1. The car's wanted branch (0x5904) is that branch: the car and its walk
   take it from the main point it hangs from (sub_4215B0). An AIW without the grid's branches (Brianza_JR) has none: the
   game aims at no slot there (0x57BC stays 0, neither the walk's 0 nor the approach): the field drives on at the file
   law until the lights, which only Space brings (spec_formation 9.7, the real game's recording 042); -1, with
   ~AI Parks On Its Grid Slot at 0. At 1 (the user's choice, port.h) the slot is aimed at all the same, as if the AIW had
   its branch: stub 0, the slot's place in pos, and the main loop's waypoint it is taken to hang from (returned): the
   one whose segment to its next holds the slot, the point before it as the AIW's branches hang theirs (the car goes
   into the slot there, Bot.slot_in; its walk ends on the slot, plan_walk). Until 23 November 2026 the port aimed at the
   main loop's waypoint nearest the slot itself, the walk's 0 there: a car past that point with its slot aimed (the
   player's car handed to the AI on its slot) stood still until the walk let it go. -1 without a slot. */
static int slot_wp_of(const Bot *b, int *stub, float pos[3]) {
    float sp[3], sy;
    int i, n, br = b->grid + track_pitlanes();
    TrackPoint p, q;
    *stub = 0;
    if (b->grid <= 0 || !track_grid(b->grid - 1, sp, &sy)) return -1;
    for (i = track_line_count() - 1; i >= 0; i--) {
        if (wp_line(i, &p) && p.branch == br) {
            *stub = 1;
            return i;
        }
    }
    if (!port_on(PORT_AI_PARKS_ON_GRID_SLOT)) return -1;
    n = nearest_branch(sp[0], sp[2], 0);
    if (n < 0 || !wp_line(n, &p)) return -1;
    memcpy(pos, sp, sizeof(sp));
    if (p.next >= 0 && p.next != n && wp_line(p.next, &q) && (sp[0] - p.x) * (q.x - p.x) + (sp[2] - p.z) * (q.z - p.z) >= 0)
        return n;
    return p.prev >= 0 && p.prev != n && wp_line(p.prev, &q) && q.branch == 0 ? p.prev : n;
}

static void form_reset(void) {
    g_form = 0;
    /* The player's timing sector and lap-open mark start each session afresh, as the cars' do. */
    memset(&g_fpl, 0, sizeof(g_fpl));
    g_sc_body = -1;
    memset(&g_lead, 0, sizeof(g_lead));
    free(g_bot[SC_I].car);
    bot_wipe(&g_bot[SC_I]);
    memset(&g_yel, 0, sizeof(g_yel));
    g_lane_in = -2;
    g_yel_prev = g_yel_track = 0;
    g_tstar = -1.0f;
    g_pl_ystat = g_pl_passes = 0;
    g_restart_head = -3;
    g_restart_crossed = 0;
    g_ydouble = 0;
    g_file_n[0] = g_file_n[1] = 0;
    g_files_load = 0;
}

/* The safety car while it is in the session (parked, leading or going in): its pose carried on between two ticks like
   the AI cars', wheel turn and front steer, body and paint. */
int ai_safety_car(float pos[3], float rot[9], float *roll, float *steer, int *body, char *dir, size_t dcap, char *livery, size_t lcap) {
    const Bot *b = sc_bot();
    if (!g_lead.shown || g_sc_body < 0 || !b->car) return 0;
    pose_now(b, pos, rot);
    if (roll) *roll = b->roll;
    if (steer) *steer = b->steer;
    if (body) *body = g_sc_body;
    if (dir && dcap) str_copy(dir, dcap, g_sc_dir);
    if (livery && lcap) str_copy(livery, lcap, g_sc_livery);
    return 1;
}

/* ---- The multiplayer's safety car (spec_multijoueur 8.9: on a client, the server's: class 3 subtypes 24 to 27 switch it
   on and off, sub_5B29F0; its states travel as slot 104's, its line crossings as the server's, slot 104 too) ---- */
static int g_sc_remote;
static void sc_line_event(void);
static AiRemoteFn g_remote_fn;
static AiRemoteCrossFn g_remote_cross_fn;

void ai_set_sc_remote(int on) {
    g_sc_remote = on != 0;
}

int ai_sc_remote(void) {
    return g_sc_remote;
}

/* The server's: shown (in the session: its car made, parked at its place until its states come), leading, waiting for
   the head of the queue, going in, parked. */
void ai_net_sc(int bits) {
    if (!g_sc_remote) return;
    if ((bits & 1) && !g_lead.shown && g_count > 0) {
        g_lead.tried = 1;
        sc_park_home();
    }
    if (!(bits & 1)) return;
    g_lead.on = (bits & 2) != 0;
    g_lead.wait = (bits & 4) != 0;
    g_lead.want_pit = (bits & 8) != 0;
    g_lead.parked = (bits & 16) != 0;
}

int ai_sc_bits(void) {
    if (!g_lead.shown) return 0;
    return 1 | (g_lead.on ? 2 : 0) | (g_lead.wait ? 4 : 0) | (g_lead.want_pit ? 8 : 0) | (g_lead.parked ? 16 : 0);
}

/* The safety car's line crossings on the server (its clients take them, slot 104): set by net.c. */
static void (*g_sc_cross_hook)(int line, double crossing);

void ai_set_sc_cross_hook(void (*hook)(int line, double crossing)) {
    g_sc_cross_hook = hook;
}

/* A client's safety car at each tick: its pose from the server's states (the remote source, index -2), its waypoint
   found again from there, its crossings the server's (sc_line_event at the line); nothing driven here. */
static void sc_remote_tick(Bot *b, float dt, double clock) {
    static const int bit[3] = {TRIGGER_FINISH, TRIGGER_SECTOR1, TRIGGER_SECTOR2};
    AiRemote r;
    int k, line;
    double cross_t;
    float into;
    memset(&r, 0, sizeof(r));
    if (!g_remote_fn || !g_remote_fn(-2, clock, &r) || !r.shown) {
        b->speed = 0;
        return;
    }
    memcpy(b->pos, r.pos, sizeof(b->pos));
    memcpy(b->rot, r.rot, sizeof(b->rot));
    memcpy(b->vel, r.vel, sizeof(b->vel));
    memcpy(b->show_v, r.cvel, sizeof(b->show_v));
    memcpy(b->show_w, r.cw, sizeof(b->show_w));
    b->yaw = sim_atan2f(b->rot[6], b->rot[8]);
    b->speed = sqrtf(r.vel[0] * r.vel[0] + r.vel[1] * r.vel[1] + r.vel[2] * r.vel[2]);
    for (k = 0; k < 4; k++) {
        if (dt > 0) b->wroll[k] += r.wheel[k] * dt;
        b->wspin[k] = r.wheel[k];
        b->woff[k][0] = b->woff[k][2] = 0;
        b->woff[k][1] = r.susp[k];
    }
    b->roll = b->wroll[0];
    b->state = g_lead.parked ? ST_GARAGE : r.in_pits ? ST_PIT : ST_TRACK;
    if (b->car) {
        phys_state_use(b->car);
        phys_set_motion(r.pos, r.rot, r.vel, r.w);
        phys_ref_point(b->front_z, b->ref);
        phys_cg_world(b->cgw);
        phys_state_save(b->car);
    }
    reacquire(b);
    b->trig_met = 0;
    while (g_remote_cross_fn && g_remote_cross_fn(-2, &line, &cross_t, &into)) {
        if (line < 0 || line > 2) continue;
        b->trig_met = bit[line];
        if (bot_line(b)) sc_line_event();
        b->trig_met = 0;
    }
    bot_line(b);
    b->prev_valid = 1;
}

/* The safety car's place for the Automap (sub_4B9E70 draws it while it is shown, byte_B21C94): its scoring distance. */
int ai_sc_score(AiScore *o) {
    const Bot *b = sc_bot();
    if (!o) return 0;
    memset(o, 0, sizeof(*o));
    if (!g_lead.shown || !b->car) return 0;
    o->tsec = b->stsec;
    o->mark = 1;
    o->dist = b->fprog;
    o->hold = b->sdist;
    return 1;
}

/* The safety car while it is shown, for the vehicle labels (sub_4BA630: its name over it whatever Safety Car
   Collidable): its pose and the top of its box (1.2 m without one). */
int ai_sc_label(float pos[3], float rot[9], float *top) {
    const Bot *b = sc_bot();
    const AiVeh *v;
    if (!g_lead.shown || !b->car) return 0;
    memcpy(pos, b->pos, sizeof(b->pos));
    memcpy(rot, b->rot, sizeof(b->rot));
    v = veh_of(b);
    *top = v->box ? v->box_hi[1] : 1.2f;
    return 1;
}

/* The safety car as a car the others can hit (Safety Car Collidable, 1 by default): immovable, it takes nothing back. */
int ai_sc_rival(PhysRival *r) {
    const Bot *b = sc_bot();
    const AiVeh *v;
    if (!r || !g_lead.shown || !b->car || settings_value("Safety Car Collidable", 1.0f) < 1.0f) return 0;
    memset(r, 0, sizeof(*r));
    memcpy(r->pos, b->pos, sizeof(r->pos));
    memcpy(r->rot, b->rot, sizeof(r->rot));
    memcpy(r->vel, b->vel, sizeof(r->vel));
    r->id = -2;
    r->grid = AI_GRID_SC;
    v = veh_of(b);
    r->box = v->box;
    memcpy(r->lo, v->box_lo, sizeof(r->lo));
    memcpy(r->hi, v->box_hi, sizeof(r->hi));
    memcpy(r->cg, v->cg, sizeof(r->cg));
    r->fixed = 1;
    return 1;
}

/* The two files (sub_486800, at the race's loading): grid slots 1 and 2 and the main loop's waypoint nearest the pole
   (its perpendicular); the odd grid numbers make file A when slot 2 lies on that side (or no such waypoint), else
   file B; the cars added by grid number, each following the one before it in its file, the head the leader (-2); the
   player like any car. The cars on their grid slots (the formation's start) or, with garage_too, every car of the field
   (the loading, the cars in their garages). Fills the files and each car's file, rank and followed car (the player's in
   g_fpl); ents gets the cars in grid order as they went in, pole_side where the fourth slot's column lies from the
   pole's. */
static int files_make(int player_grid, int garage_too, int *ents, int *pole_side) {
    float g0[3], g1[3], g2[3], g3[3], yaw;
    int odd_a = 1, i, f, grids[g_count + 1], all[g_count + 1], n = 0, m = 0;
    TrackPoint p;
    *pole_side = 0;
    g_file_n[0] = g_file_n[1] = 0;
    /* Pole side: where the fourth slot's column lies from the pole's. Files: the column of slot 1 is file A
       when slot 2 lies on the waypoint's perpendicular side. */
    if (track_grid(0, g0, &yaw) && track_grid(2, g2, &yaw) && track_grid(3, g3, &yaw))
        *pole_side = (g0[0] - g2[0]) * (g3[2] - g2[2]) - (g3[0] - g2[0]) * (g0[2] - g2[2]) < 0;
    if (track_grid(0, g0, &yaw) && track_grid(1, g1, &yaw)) {
        int w = nearest_branch(g0[0], g0[2], 0);
        if (w >= 0 && wp_line(w, &p) && !(p.px * g1[0] + p.pz * g1[2] >= p.px * g0[0] + p.pz * g0[2])) odd_a = 0;
    }
    /* Entries by grid number. */
    for (i = 0; i < g_count; i++) {
        if (g_bot[i].grid > 0 && g_bot[i].state == ST_GRID) {
            all[n] = i;
            grids[n] = g_bot[i].grid;
            n++;
        } else if (garage_too && g_bot[i].car && g_bot[i].gnum > 0) {
            all[n] = i;
            grids[n] = g_bot[i].gnum;
            n++;
        }
    }
    if (player_grid >= 0) {
        all[n] = FORM_PLAYER;
        grids[n] = player_grid + 1;
        n++;
    }
    for (i = 1; i < n; i++) {
        int j;
        for (j = i; j > 0 && grids[j] < grids[j - 1]; j--) {
            int t = grids[j];
            grids[j] = grids[j - 1];
            grids[j - 1] = t;
            t = all[j];
            all[j] = all[j - 1];
            all[j - 1] = t;
        }
    }
    for (i = 0; i < n; i++) {
        int odd = grids[i] % 2 == 1, e = all[i], fol;
        f = (odd == odd_a) ? 0 : 1;
        if (g_file_n[f] >= GAME_FIELD_MAX) continue;
        fol = g_file_n[f] > 0 ? g_file[f][g_file_n[f] - 1] : -2;
        if (e == FORM_PLAYER) {
            g_fpl.file = f;
            g_fpl.rank = g_file_n[f];
            g_fpl.follow = fol;
        } else {
            g_bot[e].ffile = f;
            g_bot[e].frank = g_file_n[f];
            g_bot[e].follow = fol;
        }
        g_file[f][g_file_n[f]++] = e;
        ents[m++] = e;
    }
    return m;
}

/* The files of the race's loading (sub_489470 -> sub_486800), for a formation or a rolling start: every car of the
   field in them, in its garage too (the reconnaissance), the player too. Vf and Vp of the session (the file law reads
   them from the loading on). A car in its garage stands still: its lap distance and position along the files (counter
   0) are taken at its place once, as the game's lap distance reads it there (sub_595A30: the nearest waypoint of any
   branch, the timing sector's cut). The formation's start makes the files again from the grid (ai_form_begin); the
   game keeps those of the loading, which hold the same cars in the same order. */
void ai_files_load(int type, float vf, float vp, int player_grid) {
    int ents[g_count + 1], n, i, ps;
    g_files_load = 0;
    g_file_n[0] = g_file_n[1] = 0;
    if (type != 1 && type != 2) return;
    if (g_no_player) player_grid = -1;
    g_vf = vf > 1.0f ? vf : game_kph_ms(80.0f);
    g_vp_form = vp > 1.0f ? vp : game_kph_ms(80.0f);
    n = files_make(player_grid, 1, ents, &ps);
    for (i = 0; i < n; i++) {
        Bot *b = &g_bot[ents[i]];
        float pt[3], s;
        int w, sec;
        if (ents[i] == FORM_PLAYER) continue;
        bot_point(b, pt);
        w = nearest_branch(pt[0], pt[2], -1);
        if (w < 0) continue;
        s = lap_s(w, pt, &sec);
        b->fprog = s_cut(s, b->tsec, sec);
        b->fx = (float)b->flaps * lap_len() + b->fprog;
    }
    g_files_load = 1;
}

void ai_form_begin(int type, float vf, float vp, int rolling_loc, int player_grid, double clock) {
    float L = lap_len();
    int pole_side = 0, i, ents[g_count + 1], n;
    /* Without the local player's car (the kiosk) the files are the field's alone. */
    if (g_no_player) player_grid = -1;
    g_form = type == 1 || type == 2 ? type : 0;
    g_form_t0 = clock;
    g_vf = vf > 1.0f ? vf : game_kph_ms(80.0f);
    g_vp_form = vp > 1.0f ? vp : game_kph_ms(80.0f);
    g_park_a = port_value(PORT_AI_GRID_PARK_DECEL);
    g_file_n[0] = g_file_n[1] = 0;
    g_files_load = 0;
    g_ts = clock;
    g_follow_t = clock;
    g_roll_d = 50.0f + 50.0f * unit_rand();
    memset(&g_fpl, 0, sizeof(g_fpl));
    g_bot[PL_ID].left_form = 0;
    if (!g_form) return;
    n = files_make(player_grid, 0, ents, &pole_side);
    for (i = 0; i < n; i++) {
        int e = ents[i];
        if (e == FORM_PLAYER) {
            /* The player sits on their slot: counted from there (their pose reaches the AI only at its next tick). */
            float sp[3], sy;
            g_fpl.on = 1;
            g_fpl.flaps = 0;
            if (track_grid(player_grid, sp, &sy)) {
                int w = nearest_branch(sp[0], sp[2], 0), sec;
                float s = lap_s(w, sp, &sec);
                g_fpl.seen = 1;
                g_fpl.tsec = 0;
                g_fpl.met = 0;
                g_fpl.prog = s_cut(s, g_fpl.tsec, sec);
                g_fpl.x = g_fpl.prog;
            }
        } else {
            Bot *b = &g_bot[e];
            b->fline = parity_line(b->grid, pole_side);
            b->form = g_form == 1 ? 24 : 17;
            b->slot_armed = 0;
            b->slot_in = 0;
            b->form_done = 0;
            b->keep_file = 0;
            b->left_form = 0;
            b->fout = 99999.9f;
            b->fboost = 0;
            b->sec1 = 0;
            b->slot_wp = slot_wp_of(b, &b->slot_stub, b->slot_pos);
            leave_slot(b);
            b->lat_set = 0;
            b->line = b->fline;
            b->fade_w = 0;
            /* Queue counters from 0 at the formation (spec_safetycar 3.5.1). */
            b->flaps = 0;
            bot_line_init(b);
        }
    }
    g_pl_tok = 0;
    (void)L;
    if (g_form == 2 && !g_sc_remote && sc_setup()) {
        /* The safety car leads from [AUX] 0 (RollingStartLoc 0), else from its place [AUX] 1 (on a multiplayer client
           the server's, ai_net_sc). */
        float pos[3], yaw;
        if (rolling_loc == 0 && track_aux(0, pos, &yaw)) sc_place(pos, yaw, 0, 0);
        else if (g_lead.park_ok) sc_place(g_lead.park, g_lead.park_yaw, 0, -1);
        else sc_park_home();
        sc_activate(1, pole_side);
    }
}

/* Positions along the lap, the leader and, each second, who follows whom. */
static void form_track(float dt, double clock) {
    int i;
    if (!g_form) return;
    /* The positions move with each car's step (bot_line, player_line); the first crossing of the line arms the approach
       of the slot before a standing start (line_event). */
    (void)i;
    (void)dt;
    /* Each second (sub_486690): the clock's double less the last one's float, at 24 bits, at least 1 s away; the new
       one the double's float. Until 27 November 2026 the AI's float copy against the last one + 1. */
    if (fabsf(CLK24(g_follow_t - clock)) >= 1.0f) {
        g_follow_t = clock;
        /* ArcadeSupport at a rolling start: the steward does no upkeep of the files in the formation (sub_48B200 skips
           sub_486690, spec_petits_systemes 1); who follows whom stays as the files were made. */
        if (!(g_arcade && g_form == 2)) form_follow(clock);
    }
}

void ai_set_arcade(int on) {
    g_arcade = on;
}

/* ~AI Parks On Its Grid Slot on a slot without its branch: the way down to the slot (the port's, no rule of the game
   parks a car there; manual, "Formation before a standing start on an AIW without the slots' branches: the real game
   and the port's choice"). Every car follows the same speed profile of its distance to its own slot, a ceiling with the
   file law (ceiling A): from the formation's Vf it slows at ~AI Grid Park Deceleration (g_park_a, 2 m/s^2) to a
   walking pace, rolls the last metres at that pace and stops gently 0.25 m short of the slot, then is set on it once
   stopped. A car nearer its slot than the car before it in its file is to its own (the field closer than the grid)
   is always as slow or slower: the gaps open to the grid's and never close. The values below are the port's: */
#define PARK_CRAWL_V 2.0f    /* m/s, the walking pace of the last metres (7.2 km/h) */
#define PARK_CRAWL_M 6.0f    /* m rolled at that pace before the stop (a car's length and a half) */
#define PARK_STOP_DECEL 1.0f /* m/s^2, the stop from that pace (0.1 g: 2 m, 2 s) */
#define PARK_STOP_AT 0.25f   /* m short of the slot where the profile stops the car: the middle of the approach's 0.5 m */
#define PARK_HALT_V 0.1f     /* m/s, stopped: under it, within the approach's 0.5 m, the car is set on its slot */
#define PARK_LEAD_S 0.5f     /* s the profile is read ahead of the car: ceiling A's pass brakes in proportion to the
                                excess over half a second of the car's braking (pedal_pass, its a4), so a car following
                                a falling ceiling runs that much above it; read that far ahead, it is on the profile */

/* The profile's speed at go m short of the stop point (go = distance to the slot - PARK_STOP_AT). */
static float park_speed(float go, float a) {
    float stop_m = PARK_CRAWL_V * PARK_CRAWL_V / (2.0f * PARK_STOP_DECEL);
    if (go <= 0) return 0;
    if (go <= stop_m) return sqrtf(2.0f * PARK_STOP_DECEL * go);
    if (go <= stop_m + PARK_CRAWL_M) return PARK_CRAWL_V;
    return sqrtf(PARK_CRAWL_V * PARK_CRAWL_V + 2.0f * a * (go - stop_m - PARK_CRAWL_M));
}

/* Approach of the slot once the line is crossed, the slot ahead of the car: within 40 m the aimed latitude
   is the slot's; within 10 m (along and in 3D) the wanted speed is 0.8 x the distance left; under 0.5 m left
   the car stops on its slot (the game's state 1; the slot no longer aimed at). Returns 1 while the speed law applies,
   with the wanted speed. The game's approach (sub_429D50) needs the slot aimed at (0x57BC, whatever the state), the
   byte "first intermediate crossed in the formation's phase" (sec1) and the phase 3; sec1 is set only in that phase and
   every placement clears both.
   A slot without its branch with ~AI Grid Park Deceleration over 0 (the port's profile, park_speed): the latitude the
   same; the wanted speed is the profile's at the car's distance to the slot along the lap (its 3D distance along the
   slot's heading within 10 m), a ceiling of the pedals (returns 2) in place of the game's law, and the car is set on its
   slot within the 0.5 m once under 0.1 m/s (the profile's 0 holds it there until then). */
static int slot_approach(Bot *b, float *want) {
    float pos[3], yaw, ref[2], fx, fz, dx, dz, d, along;
    int port = !b->slot_stub && g_park_a > 0;
    TrackPoint pc;
    if (!b->slot_armed || !b->sec1 || g_race.phase != 3) return 0;
    slot_pose(b, pos, &yaw);
    bot_ref(b, ref);
    fx = -sim_sinf(yaw);
    fz = -sim_cosf(yaw);
    dx = pos[0] - ref[0];
    dz = pos[2] - ref[1];
    d = sqrtf(dx * dx + dz * dz);
    along = dx * fx + dz * fz;
    /* A slot left behind (just after the line on a grid behind it) is not approached; the profile reads the lap
       beyond 10 m, where the slot's heading says nothing of the way. */
    if (along < -1.0f && (!port || d < 10.0f)) return 0;
    if (d < 40.0f && b->aim_ok && wp_line(b->aim_wp, &pc)) {
        b->force_on = 1;
        b->force_lat = point_lat(&pc, pos);
    }
    if (port) {
        float go;
        if (d < 10.0f) {
            go = along - PARK_STOP_AT;
        } else {
            float r3[3];
            r3[0] = ref[0];
            r3[1] = 0;
            r3[2] = ref[1];
            go = wrap_lap(lap_s(b->slot_wp, b->slot_pos, 0) - lap_s(b->wp, r3, 0)) - PARK_STOP_AT;
        }
        go -= b->speed * PARK_LEAD_S;
        if (!(along < 0.5f && d < 10.0f && b->speed < PARK_HALT_V)) {
            *want = (along < 0.5f && d < 10.0f) ? 0 : park_speed(go, g_park_a);
            return 2;
        }
    }
    if (along < 0.5f && d < 10.0f) {
        float cl = sqrtf(b->rot[6] * b->rot[6] + b->rot[8] * b->rot[8]);
        slot_note(b, along, dx * fz - dz * fx, cl > 1.0e-4f ? (-b->rot[6] * fx - b->rot[8] * fz) / cl : 0);
        b->form = 0;
        b->form_done = 1;
        b->force_on = 0;
        b->slot_armed = 0;
        b->state = ST_GRID;
        return -1;
    }
    if (along < 10.0f && d < 10.0f) {
        *want = 0.8f * along;
        return 1;
    }
    return 0;
}

/* Formation before a standing start: AI cars that count for the lights. The player's car is the caller's (race.c, the
   game's rule for the player's), but while the AI drives it on the port's way to a slot without its branch (slot_aligned)
   it is also one not lined up here until it is set on its slot: the lights' placing would stop it at once, still
   rolling, or move it the last metre. */
void ai_form_alignment(int *cars, int *misaligned, int *moving) {
    int i, n = 0, m = 0, mv = 0;
    for (i = 0; i < g_count; i++) {
        const Bot *b = &g_bot[i];
        if (b->grid <= 0) continue;
        n++;
        if (!slot_aligned(b)) {
            m++;
            if (b->vel[0] * b->vel[0] + b->vel[2] * b->vel[2] > 1.0f) mv++;
        }
    }
    {
        const Bot *b = &g_bot[PL_ID];
        if (g_pl_ai && b->car && b->grid > 0 && b->slot_armed && !b->slot_stub && g_park_a > 0 && b->state != ST_GRID) {
            m++;
            if (b->vel[0] * b->vel[0] + b->vel[2] * b->vel[2] > 1.0f) mv++;
        }
    }
    if (cars) *cars = n;
    if (misaligned) *misaligned = m;
    if (moving) *moving = mv;
}

static void opp_place_reset(Bot *b);

/* The lights launch: every AI car not lined up goes onto its slot, stopped; the player's car too when the AI drives it
   (an AI car of the game's, type 1). The phase's placing makes every car's AI again (sub_464AE0 -> sub_47FA60 ->
   sub_4304B0, lined up or not): waiting (state 0), its stuck watch started afresh (the port's 4 s check: a car that
   ended its formation within 1 m of its last check backed off its slot at the green). */
void ai_form_teleport(void) {
    int i;
    for (i = -1; i < g_count; i++) {
        Bot *b = i < 0 ? &g_bot[PL_ID] : &g_bot[i];
        if (i < 0 && (!g_pl_ai || !b->car)) continue;
        if (b->grid <= 0 || b->state == ST_GARAGE) continue;
        if (!slot_aligned(b)) put_on_slot(b);
        b->form = 0;
        b->form_done = 0;
        b->force_on = 0;
        b->slot_armed = 0;
        b->state = ST_GRID;
        b->stuck_next = 0;
        b->rec = REC_NONE;
        opp_place_reset(b);
    }
    /* The loaded car: the player's, or its copy when the AI drives it. */
    if (g_pl_ai && g_bot[PL_ID].car) phys_state_load(g_bot[PL_ID].car);
    else if (g_hold) phys_state_load(g_hold);
}

/* The rolling start's skip (sub_4863B0, spec_formation 3.8), 3 s after it was asked. Only with a [TELEPORT] of index 0:
   every car of the field out of its garage goes to the [TELEPORT] of its grid number - 1 (held to 0 .. field - 1), not
   set on the ground (sub_59C540 without it), moving at v along its nose (sub_5A1100), its timing sector 2, its pit lane
   left (sub_560490 without a true exit: nothing for a car on the track); every car's queue counter from 0 and its AI
   made again (sub_42D560 with 0: the smoothed output 2 Vf, 1 s of boost, the nearest point of the main line, the
   formation's mode); the safety car back to its place and out of service. The player's car is the AI's (slot PL_ID)
   when the AI drives it, else pl_pose gets its pose (pos, yaw; 0 when it is in its garage or has no grid slot). Returns
   0 without [TELEPORT] 0 (the formation goes on). */
int ai_form_skip(float v, int field, double clock, float pl_pos[3], float *pl_yaw) {
    float tp[3], ty;
    int i, n = field > 0 ? field : 1;
    if (pl_pos) pl_pos[0] = pl_pos[1] = pl_pos[2] = 0;
    if (!track_teleport(0, tp, &ty) || (tp[0] == 0 && tp[1] == 0 && tp[2] == 0)) return 0;
    for (i = -1; i < g_count; i++) {
        int is_pl = i < 0, grid = is_pl ? (g_fpl.on ? g_pl_grid + 1 : 0) : g_bot[i].grid, k;
        Bot *b = is_pl ? &g_bot[PL_ID] : &g_bot[i];
        float pos[3], yaw, ang[3], org[3], from[3];
        if (is_pl) g_fpl.flaps = 0;
        if (grid <= 0) continue;
        k = grid - 1;
        if (k > n - 1) k = n - 1;
        if (k < 0) k = 0;
        if (!track_teleport(k, pos, &yaw)) continue;
        if (is_pl && !(g_pl_ai && b->car)) {
            if (pl_pos) memcpy(pl_pos, pos, sizeof(float) * 3);
            if (pl_yaw) *pl_yaw = yaw;
            g_fpl.tsec = 2;
            /* The human car's AI is made again too: its slow-car test's last good instant the double + 5 s. */
            g_pl_tok = (float)(clock + 5.0);
            continue;
        }
        if (!b->car || b->state == ST_GARAGE) continue;
        memcpy(from, b->pos, sizeof(from));
        phys_state_load(b->car);
        ang[0] = ang[2] = 0;
        ang[1] = yaw;
        phys_origin_for(b->front_z, pos, ang, org);
        phys_recover(org, ang);
        phys_set_forward_speed(v);
        capture(b);
        b->place_t = clock;
        b->state = ST_TRACK;
        b->wp = nearest_branch(b->pos[0], b->pos[2], 0);
        b->lat_set = 0;
        b->force_on = 0;
        b->flaps = 0;
        b->tsec = 2;
        {
            int sec;
            float s = bot_lap_s(b, &sec);
            bot_place(b, s, sec);
        }
        if (b->form) b->form = g_form == 1 ? 24 : 17;
        b->fout = 2.0f * g_vf;
        b->fboost = (float)clock + 1.0f;
        /* The slow-car tests' last good instant the session's double + 5 s (sub_42D560): moving at 0.75 Vf, far under
           its line speed, the car posts no slow-car mark for 6 s. */
        b->ok_t = (float)(clock + 5.0);
        b->sec1 = 0;
        ai_reloc_note(is_pl ? -1 : i, "skip-formation", from, b->pos, 0);
    }
    if (g_hold) phys_state_load(g_hold);
    /* The safety car leaves the formation: at its place, out of service (a multiplayer client's is the server's). */
    if (g_lead.shown && !g_sc_remote) sc_park_home();
    if (!g_sc_remote) g_lead.on = 0;
    return 1;
}

/* Rolling start: green 1 s after the leader is out of the way, the head of file B (else A) is in the last
   quarter of the lap, past the pole's rolling position + D (while more than 1.75 s from the line), both
   heads at least 1.5 s from the line, and the files settled for 2 s. */
static int g_rr_why;  /* the last green test's failing condition (test log) */
static float g_rr_s;
static int g_rr_calls;

static int roll_ready(double clock) {
    float L = lap_len(), sH, vH;
    int H;
    g_rr_calls++;
    g_rr_why = 1;
    if (g_lead.on) return 0;
    H = g_file_n[1] > 0 ? g_file[1][0] : (g_file_n[0] > 0 ? g_file[0][0] : -1);
    g_rr_why = 2;
    if (H < 0 || !ent_ok(H)) return 0;
    sH = ent_prog(H);
    vH = ent_v(H);
    g_rr_s = sH;
    g_rr_why = 3;
    if (sH < 0.75f * L) return 0;
    g_rr_why = 4;
    {
        float pos[3], yaw;
        TrackPoint w;
        int wi;
        if (track_teleport(0, pos, &yaw) && (wi = nearest_branch(pos[0], pos[2], 0)) >= 0 && wp_line(wi, &w) &&
            sH < L - 1.75f * vH) {
            float rel = sH - aiw_score(wi, &w);
            while (rel > 0.5f * L) rel -= L;
            while (rel < -0.5f * L) rel += L;
            if (rel < g_roll_d) return 0;
        }
    }
    g_rr_why = 5;
    if (sH + 1.5f * vH > L) return 0;
    g_rr_why = 6;
    if (g_file_n[0] > 0 && g_file[0][0] != H && ent_ok(g_file[0][0]) && ent_prog(g_file[0][0]) + 1.5f * ent_v(g_file[0][0]) > L) return 0;
    g_rr_why = 7;
    if (clock < CLK24(g_ts + 2.0f)) return 0;
    g_rr_why = 0;
    return 1;
}

int ai_rolling_ready(double clock) {
    return g_form == 2 && roll_ready(clock);
}

/* ---- Full-course yellow (spec_drapeaux 3.4, spec_safetycar 3.2.3 and 3.5, spec_tick 3.3 and 4.3, spec_stands 3.5) ----
   race.c runs the caution cycle on what this block reports: 0 none, 1 pending, 2 pits closed (closed to the player with
   ClosePits; the AI asks for no stop in it either way), 3 pits open to the lead lap, 4 open, 5 last lap, 6 restart.
   Each car joins the queue (status 10) at a crossing of the timing line once the caution is out and once it has run (a
   lap, or sector 1 seen), in state 1 only when no car with more laps is still out of it: in the order of the race. Its
   queue counter then counts only its crossings made in the queue; each crossing of the safety car from sector 2 takes
   one off everyone's, so the positions n L + s stay continuous. The single file is the game's second file (file 1
   here): state 21, the outside line 9. At a double-file restart (state 5, DoubleFileRestarts) the lead-lap cars stay
   there and the cars a lap down go to the first file (state 22, the inside line 7). A car in the pits leaves the queue;
   back out of the lane under the caution it goes to the tail without status 10 (counter -1 when it comes out 200 m ahead
   of the safety car), which it takes at its next line. At the green (6) the leader races at once and the rest keep
   their file to the line (mode 7); the cycle ends once the safety car is in and the car that led the queue crossed. */
static int ent_flaps(int e) {
    return e == FORM_PLAYER ? g_fpl.flaps : g_bot[e].flaps;
}

/* Ranks and followed cars of a file after a change: each follows the one before it, the head the leader. */
static void file_fix(int f) {
    int k;
    for (k = 0; k < g_file_n[f]; k++) {
        int e = g_file[f][k], fol = k > 0 ? g_file[f][k - 1] : -2;
        if (e == FORM_PLAYER) {
            g_fpl.file = f;
            g_fpl.rank = k;
            g_fpl.follow = fol;
        } else {
            g_bot[e].ffile = f;
            g_bot[e].frank = k;
            g_bot[e].follow = fol;
        }
    }
}

static void file_drop(int e) {
    int f, k, j;
    for (f = 0; f < 2; f++) {
        for (k = 0; k < g_file_n[f]; k++) {
            if (g_file[f][k] != e) continue;
            for (j = k; j + 1 < g_file_n[f]; j++) g_file[f][j] = g_file[f][j + 1];
            g_file_n[f]--;
            file_fix(f);
            break;
        }
    }
    if (e == FORM_PLAYER) g_fpl.on = 0;
    else if (e >= 0 && e < g_count) g_bot[e].yq = 0;
}

static int in_file(int e) {
    int f, k;
    for (f = 0; f < 2; f++) {
        for (k = 0; k < g_file_n[f]; k++) {
            if (g_file[f][k] == e) return 1;
        }
    }
    return 0;
}

/* To the tail of the queue (spec_safetycar 3.2.3, sub_484B70 as a landmark): the second file (file 1), or after a
   double-file split the second file for a car on the leader's lap (at most one behind) and the first for the rest.
   status10: it takes the yellow now (t*: 2 s with every car marking its waypoint at its own speed). */
static int ent_laps(int e);
static int leader_e(void);
static void frz_file(void);
static void yel_join(int e, double clock, int status10) {
    int f = 1;
    if (g_file_n[0] + g_file_n[1] == 0) g_ts = clock;
    if (g_ydouble) {
        int lead = leader_e();
        if (ent_laps(e) < ent_laps(lead) - 1) f = 0;
    }
    if (!in_file(e) && g_file_n[f] < GAME_FIELD_MAX) {
        g_file[f][g_file_n[f]++] = e;
        file_fix(f);
        /* The single file in the frozen order while there is one (sub_484B70). */
        if (f == 1 && !g_ydouble) frz_file();
    }
    if (e == FORM_PLAYER) {
        g_fpl.on = 1;
        if (status10) g_pl_ystat = 10;
    } else {
        Bot *b = &g_bot[e];
        b->yq = 1;
        if (status10) b->ystat = 10;
        b->yel = b->ffile == 1 ? 21 : 22;
        b->yfail = 0;
        b->fout = 2.0f * g_vf;
        b->fboost = 0;
        b->keep_file = 0;
    }
    if (status10 && g_yel.state >= 1 && g_yel.state != 6) g_tstar = CLK24(clock + 2.0f);
}

/* The leader of the race: the AI car placed first, else the player. */
static int leader_e(void) {
    int i;
    for (i = 0; i < g_count; i++) {
        if (g_place[i] == 1) return i;
    }
    return FORM_PLAYER;
}

static int ent_laps(int e) {
    if (e == FORM_PLAYER) return g_yel.player_laps;
    return e >= 0 && e < g_count ? g_bot[e].laps : 0;
}

/* A double-file restart (state 5, sub_485020): the queue is split on laps - queue counter; the cars with the highest
   value (the leader's lap) stay in the second file (outside, 21), the others go to the first (inside, 22). */
static void yel_split(void) {
    int all[g_file_n[0] + g_file_n[1] + 1], n = 0, k, best = -1000000;
    for (k = 0; k < g_file_n[1]; k++) all[n++] = g_file[1][k];
    for (k = 0; k < g_file_n[0]; k++) all[n++] = g_file[0][k];
    for (k = 0; k < n; k++) {
        int v = ent_laps(all[k]) - ent_flaps(all[k]);
        if (v > best) best = v;
    }
    g_file_n[0] = g_file_n[1] = 0;
    for (k = 0; k < n; k++) {
        int f = ent_laps(all[k]) - ent_flaps(all[k]) >= best ? 1 : 0;
        if (g_file_n[f] < GAME_FIELD_MAX) g_file[f][g_file_n[f]++] = all[k];
    }
    file_fix(0);
    file_fix(1);
    for (k = 0; k < n; k++) {
        if (all[k] != FORM_PLAYER && all[k] >= 0 && all[k] < g_count) g_bot[all[k]].yel = g_bot[all[k]].ffile == 1 ? 21 : 22;
    }
    g_ts = g_clock;
}

/* Pit decision under the caution, pits open (spec_stands 3.5): a finished car or one that has to pit for damage; worn
   tyres (the four wear grips under 0.815 on average, or half the PitWindow gone); in a race, fuel that would cross a
   multiple of a full tank on the next lap, under 2 laps of fuel, or a full tank now reaching the end (splash). */
static int fuel_laps(float litres);
static int session_laps(void);
static void yel_pit_decision(Bot *b) {
    AiVeh *const AV = veh_sel(b);
    int f, R, T;
    if (b->want_pit || b->to_box || b->state != ST_TRACK || b->retired) return;
    if (b->finished || b->mech == 1) {
        b->want_pit = 1;
    } else {
        /* Tyres: the four wear grips average under 0.815 (with a PitWindow: half the window gone). */
        float avg = 0.25f * (b->wg[0] + b->wg[1] + b->wg[2] + b->wg[3]);
        f = fuel_laps(b->fuel);
        R = session_laps() - b->laps;
        T = fuel_laps(AV->cap);
        if (T < 1) T = 1;
        if (b->window > 0 ? b->laps - b->n0 >= b->window / 2 - 1 : avg < 0.815f) b->want_pit = 1;
        else if (g_race.race && f < R && ((R - f + 1) / T > (R - f) / T || f < 2)) b->want_pit = 1;
        else if (f < R && (float)R < AV->cap * AV->k - 0.2f) b->want_pit = 1;
    }
    /* The game has no queue of the pit here (sub_430E40): at a caution's opening every car of a pit may ask at once.
       The port's choice holds the second one a lap (stall_wait_lap). */
    stall_wait_lap(b, fuel_laps(b->fuel));
    if (b->want_pit && b->ystat == 10) b->yel = 14;
}

/* A full-width mark on the car's own waypoint, at its speed: nobody plans to go faster there. */
static void post_full(const Bot *b, int self, float hold) {
    int k = b->wp;
    float v = b->speed > 0 ? b->speed : 0;
    if (g_mk_n <= 0 || k < 0 || k >= g_mk_n || !mark_open(k)) return;
    if (g_mk_until[k] >= g_clock_s && v > g_mk_v[k]) return;
    g_mk_lo[k] = 1.0f;
    g_mk_hi[k] = -1.0f;
    g_mk_v[k] = v;
    g_mk_who[k] = self;
    if (g_mk_until[k] < g_clock_s + hold) g_mk_until[k] = g_clock_s + hold;
    g_mk_gen++;
}

/* The pits' reference of the caution cycle (sub_482FD0 as a landmark): the safety car's lap distance against X - 100 m.
   X is a float of the game that nothing writes (spec_ai_physics 9): 0, the timing line. The game folds a lap distance
   above X - 70 m back by a lap: the car is "at the reference" in the last 100 m of its lap; when it was released (or
   state 2 began) inside the window min(max(200, AIRaceTimeMid x Vf x 1.25), 0.6 L) before X - 100, one more caution lap
   is needed. Until 16 November 2026 (evening) the port took X as the pit entry. */
static float sc_ref(void) {
    return 0.0f - 100.0f;
}

static float ref_wrap(float s, float r) {
    float L = lap_len();
    if (s > r + 30.0f) return s - L;
    if (r - (L - 30.0f) > s) return s + L;
    return s;
}

static int sc_at_ref(void) {
    Bot *b = sc_bot();
    float r = sc_ref(), s;
    int sec;
    if (!g_lead.shown || b->wp < 0) return 0;
    s = ref_wrap(bot_lap_s(b, &sec), r);
    return r < s;
}

static int sc_ref_extra(void) {
    float r = sc_ref(), L = lap_len(), w = track_gdb_value("AIRaceTimeMid", 0) * g_yel.vf * 1.25f, s0;
    /* AIRaceTimeMid: a GDB key (sub_476CD0), in no installed GDB. */
    if (!(w >= 200.0f)) w = 200.0f;
    if (w > 0.6f * L) w = 0.6f * L;
    s0 = ref_wrap(g_lead.s0, r);
    return r - w < s0;
}

/* A crossing of the timing line by a car of the field or the player (spec_safetycar 3.5.1). From state 1 to 5 of the
   caution the queue counter keeps only the crossings made in the queue (status 10): a car outside it gets its +1 back
   whether it joins at this crossing or not (sub_46A5C0 as a landmark, spec_classement). Until 12 November (night) a car
   kept by the race to the line (a car with more laps not yet in the queue) or not yet started kept the +1: it joined
   one crossing later a lap ahead of the head in x, and the file law held it at 5 m/s while the leaders lapped it
   (Brianza_JR, form2 yellow). */
static void line_event(int e, double clock) {
    int st = g_yel.state, *qn, *ys, ran, eligible;
    Bot *b = e == FORM_PLAYER ? 0 : &g_bot[e];
    qn = b ? &b->flaps : &g_fpl.flaps;
    ys = b ? &b->ystat : &g_pl_ystat;
    (*qn)++;
    if (*ys == 9) *ys = 0;
    if (e == g_restart_head) g_restart_crossed = 1;
    if (b && b->lucky) b->lucky = 0;
    if (!g_yel_track) return;
    if (st == 0 || st == 6) {
        if (*ys == 10) *ys = 0;
        return;
    }
    if (st < 1 || st > 5) return;
    ran = b ? (b->laps > 0 || (b->s1 & 1)) : (g_yel.player_laps > 0 || g_fpl.tsec >= 1 || g_fpl.ran);
    eligible = b ? (b->state == ST_TRACK && !b->retired && !b->finished && !b->lucky) : (g_player_on && !g_yel.player_out);
    if (*ys != 10) {
        (*qn)--;
        if (!ran || !eligible) return;
        if (st == 1) {
            int i, mine = ent_laps(e);
            for (i = 0; i < g_count; i++) {
                const Bot *o = &g_bot[i];
                if (i != e && o->car && o->ystat != 10 && !o->retired && !o->finished && o->state != ST_GARAGE && o->laps > mine) return;
            }
            if (e != FORM_PLAYER && g_player_on && g_pl_ystat != 10 && g_yel.player_laps > mine) return;
        }
        yel_join(e, clock, 1);
    } else if (eligible && !in_file(e)) {
        yel_join(e, clock, 1);
    }
}

/* ---- The frozen order (FreezeOrder) and Adjust Frozen Order (spec_drapeaux_joueur 3.14; sub_488180 state 1,
   sub_48A3B0, sub_484B70, sub_48A870 as landmarks) ----
   At the caution's state 1 with FreezeOrder, every car on the track in its physical order (raw lap distance, from
   the leader on, as a ring), each with its frozen position x0 = laps L + s; a car gone or in the pit lane leaves it; it
   is emptied when the pits open (2 -> 3 or 4). At each insertion in the single file, the file is rebuilt in that order
   (the other cars after it, in their order) and a car whose lap relation with the frozen leader of the file differs
   from the frozen one gets +-1 on its queue counter. */
typedef struct Frozen {
    int e;
    double x0;
} Frozen;
static Frozen *g_frz;
static int g_frz_n, g_frz_cap;

static double ent_xabs(int e) {
    float prog = e == FORM_PLAYER ? g_fpl.prog : g_bot[e].fprog;
    return (double)ent_laps(e) * (double)lap_len() + (double)prog;
}

static float ent_raw(int e) {
    if (e == FORM_PLAYER) {
        int w = nearest_branch(g_pl_tx[0], g_pl_tx[2], -1);
        return w >= 0 ? lap_s(w, g_pl_tx, 0) : 0;
    }
    return g_bot[e].wp >= 0 ? bot_lap_s(&g_bot[e], 0) : 0;
}

static int frz_on_track(int e) {
    TrackPoint p;
    if (e == FORM_PLAYER) return g_player_on && !g_yel.player_out;
    if (e < 0 || e >= g_count) return 0;
    if (!g_bot[e].car || g_bot[e].state != ST_TRACK || g_bot[e].retired || g_bot[e].finished) return 0;
    return !(g_bot[e].wp >= 0 && wp_line(g_bot[e].wp, &p) && p.branch != 0);
}

static void frz_build(void) {
    int n = 0, i, j, lead = leader_e(), start = 0;
    Frozen tmp;
    float key[g_count + 1];
    if (g_frz_cap < g_count + 1) {
        g_frz_cap = g_count + 1;
        g_frz = xrealloc(g_frz, sizeof(Frozen) * (size_t)g_frz_cap);
    }
    for (i = 0; i < g_count; i++)
        if (frz_on_track(i)) g_frz[n++].e = i;
    if (frz_on_track(FORM_PLAYER)) g_frz[n++].e = FORM_PLAYER;
    for (i = 0; i < n; i++) {
        key[i] = ent_raw(g_frz[i].e);
        g_frz[i].x0 = ent_xabs(g_frz[i].e);
    }
    /* Physical order: the raw lap distance down (an insertion sort keeps equal keys in their order). */
    for (i = 1; i < n; i++) {
        float k = key[i];
        tmp = g_frz[i];
        for (j = i - 1; j >= 0 && key[j] < k; j--) {
            key[j + 1] = key[j];
            g_frz[j + 1] = g_frz[j];
        }
        key[j + 1] = k;
        g_frz[j + 1] = tmp;
    }
    /* The ring from the leader. */
    for (i = 0; i < n; i++)
        if (g_frz[i].e == lead) start = i;
    for (j = 0; j < start; j++) {
        tmp = g_frz[0];
        for (i = 0; i + 1 < n; i++) g_frz[i] = g_frz[i + 1];
        g_frz[n - 1] = tmp;
    }
    g_frz_n = n;
}

static void frz_upkeep(void) {
    int i, j = 0;
    for (i = 0; i < g_frz_n; i++)
        if (frz_on_track(g_frz[i].e)) g_frz[j++] = g_frz[i];
    g_frz_n = j;
}

static int frz_index(int e) {
    int i;
    for (i = 0; i < g_frz_n; i++)
        if (g_frz[i].e == e) return i;
    return -1;
}

/* The single file rebuilt in the frozen order, the counters corrected (sub_484B70). */
static void frz_file(void) {
    int n = g_file_n[1], old[n + 1], k, i, lead = -1, m = 0;
    double best = -1.0e300;
    float L = lap_len();
    if (g_frz_n <= 0 || n <= 0) return;
    memcpy(old, g_file[1], sizeof(int) * (size_t)n);
    for (i = 0; i < g_frz_n; i++) {
        for (k = 0; k < n && old[k] != g_frz[i].e; k++) {
        }
        if (k < n && g_frz[i].x0 > best) {
            best = g_frz[i].x0;
            lead = i;
        }
    }
    for (i = 0; i < g_frz_n; i++) {
        int e = g_frz[i].e;
        for (k = 0; k < n && old[k] != e; k++) {
        }
        if (k >= n) continue;
        g_file[1][m++] = e;
        if (lead >= 0 && i != lead) {
            int le = g_frz[lead].e, want, have;
            have = ent_laps(le) + ent_flaps(e) - ent_flaps(le) - ent_laps(e);
            want = (int)floor((g_frz[lead].x0 - g_frz[i].x0) / (double)(L > 1.0f ? L : 1.0f));
            if (want != have) {
                int d = want - have;
                if (d > 1) d = 1;
                if (d < -1) d = -1;
                if (e == FORM_PLAYER) g_fpl.flaps += d;
                else g_bot[e].flaps += d;
            }
        }
    }
    for (k = 0; k < n; k++)
        if (frz_index(old[k]) < 0) g_file[1][m++] = old[k];
    g_file_n[1] = m;
    file_fix(1);
}

void ai_frozen_adjust(int who) {
    int e = who < 0 ? FORM_PLAYER : who, k, left;
    double x, L = (double)lap_len();
    if (g_frz_n <= 0 || (e != FORM_PLAYER && (e >= g_count || g_bot[e].ystat == 10)) || (e == FORM_PLAYER && g_pl_ystat == 10)) return;
    k = frz_index(e);
    if (k < 0 || g_frz_n < 2) return;
    x = ent_xabs(e);
    for (left = g_frz_n; left > 1; left--) {
        int kb = (k + 1) % g_frz_n, kc = (kb + 1) % g_frz_n;
        Frozen *E = &g_frz[k], *B = &g_frz[kb], t;
        double a, c, m, r, i0;
        if (floor((ent_xabs(B->e) - x) / L) <= floor((B->x0 - E->x0) / L)) break;
        /* Back to the middle of B's and the next one's frozen places, modulo the lap. */
        a = B->x0;
        while (a < 0) a += L;
        a = fmod(a, L);
        c = g_frz[kc].x0;
        while (c < 0) c += L;
        c = fmod(c, L);
        if (a < c) c -= L;
        m = (a + c) * 0.5;
        while (m < 0) m += L;
        for (i0 = E->x0; i0 < 0; i0 += L) {
        }
        r = fmod(i0, L);
        E->x0 += m - r;
        if (m > r) E->x0 -= L;
        /* Its place swapped with B's in the ring; the leader's end of the list kept as the game does. */
        if (k != 0 || B->x0 >= g_frz[0].x0) {
            if (k == g_frz_n - 1) {
                for (k = k - 1; k > kb; k--) {
                    t = g_frz[k];
                    g_frz[k] = g_frz[k + 1];
                    g_frz[k + 1] = t;
                }
                k = kb + 1;
            } else {
                t = *E;
                *E = *B;
                *B = t;
                k = kb;
            }
        } else {
            int j;
            for (j = kb; j < g_frz_n - 1; j++) {
                t = g_frz[j];
                g_frz[j] = g_frz[j + 1];
                g_frz[j + 1] = t;
            }
        }
    }
}

/* A crossing of the line by the safety car from sector 2, under a caution or in the formation: one more caution lap,
   one off everyone's counter (its own stays). */
static void sc_line_event(void) {
    int i;
    if (!(g_yel.state > 0 || g_form)) return;
    g_lead.ylaps++;
    for (i = 0; i < g_count; i++) {
        g_bot[i].flaps--;
        g_bot[i].fx -= lap_len();
    }
    g_fpl.flaps--;
    g_fpl.x -= lap_len();
}

/* The caution as race.c moves it: begin, splits, the green, the end. */
static void yel_change(int from, int to, double clock) {
    int i;
    if (from == 0 && to >= 1) {
        /* Caution out: queue counters from 0, the safety car's caution laps from 0 and its sector 1. */
        g_file_n[0] = g_file_n[1] = 0;
        g_ydouble = 0;
        g_tstar = -1.0f;
        g_restart_head = -3;
        g_restart_crossed = 0;
        g_vf = g_yel.vf > 1.0f ? g_yel.vf : game_kph_ms(80.0f);
        g_vp_form = g_yel.vp > 1.0f ? g_yel.vp : game_kph_ms(80.0f);
        g_roll_d = 50.0f + 50.0f * unit_rand();
        g_follow_t = clock;
        g_fpl.on = 0;
        g_fpl.flaps = 0;
        g_pl_ystat = 0;
        for (i = 0; i < g_count; i++) {
            Bot *b = &g_bot[i];
            b->ystat = 0;
            b->yel = 0;
            b->yq = 0;
            b->flaps = 0;
            b->yst_prev = b->state;
        }
        if (!g_lead.shown && !g_sc_remote) sc_park_home();
        g_lead.ylaps = 0;
        sc_bot()->tsec = 1;
        g_yel_track = 1;
        /* FreezeOrder: the frozen order of the track (sub_488180, state 1). */
        g_frz_n = 0;
        if (g_yel.freeze) frz_build();
    }
    if ((to == 3 || to == 4 || to == 0) && from >= 1 && from <= 2) g_frz_n = 0;
    if (to == 2 && from != 2 && g_lead.on) {
        int sec;
        g_lead.s0 = bot_lap_s(sc_bot(), &sec);
    }
    if ((to == 3 || to == 4) && from != 3 && from != 4) {
        /* Pits open: every car decides at once. */
        for (i = 0; i < g_count; i++) yel_pit_decision(&g_bot[i]);
    }
    if (to == 5 && from != 5) {
        /* Last lap: the safety car goes in at the end of it; a double-file restart splits the queue. */
        if (!g_sc_remote) g_lead.want_pit = 1;
        if (g_yel.double_file) {
            g_ydouble = 1;
            yel_split();
        }
    }
    if (to == 6 && from != 6) {
        /* Green: the leader races, the rest keep their file to the line, line changes locked 4 to 13.98 s. */
        int lead = leader_e();
        g_restart_head = g_file_n[1] > 0 ? g_file[1][0] : (g_file_n[0] > 0 ? g_file[0][0] : -3);
        g_restart_crossed = 0;
        if (g_pl_ai && g_pl_ystat == 10) {
            /* The player's car driven by the AI (slot 0): as the field's. */
            Bot *b = &g_bot[PL_ID];
            b->yel = 0;
            if (g_fpl.on && lead != FORM_PLAYER) {
                b->keep_file = 1;
                b->fline = g_fpl.file == 1 ? 9 : 7;
                b->line_lock = CLK24(clock + CLK24(0.02f * (float)(200 + game_rand() % 500)));
                b->off1 = 0;
            }
        }
        for (i = 0; i < g_count; i++) {
            Bot *b = &g_bot[i];
            if (b->ystat != 10) continue;
            b->yahead = g_pl_ystat == 10 && b->yq && b->fx > g_fpl.x + 1.0f;
            b->yel = 0;
            if (b->yq && i != lead) {
                b->ystat = 9;
                b->keep_file = 1;
                b->fline = b->ffile == 1 ? 9 : 7;
                b->line_lock = CLK24(clock + CLK24(0.02f * (float)(200 + game_rand() % 500)));
                b->off1 = 0;
            } else {
                b->ystat = 0;
            }
            b->yq = 0;
        }
        if (g_pl_ystat == 10) g_pl_ystat = 9;
        g_file_n[0] = g_file_n[1] = 0;
        g_fpl.on = 0;
        g_ydouble = 0;
    }
    if (to == 0 && from != 0) {
        /* The end (or the flag under the caution): the safety car goes in. A car still in mode 21 or 22 goes to mode 7 at
           its next tick (yel_drive, sub_42C020); one in 14 keeps it to the lane, its file law on the car it follows (the
           game keeps its files until the next caution). */
        for (i = 0; i < g_count; i++) {
            Bot *b = &g_bot[i];
            b->yq = 0;
            if (b->ystat == 10) b->ystat = 0;
        }
        g_file_n[0] = g_file_n[1] = 0;
        g_fpl.on = 0;
        if (g_pl_ystat == 10) g_pl_ystat = 0;
        if (g_lead.shown && !g_lead.parked && !g_sc_remote) g_lead.want_pit = 1;
        g_ydouble = 0;
    }
}

/* Each tick: the safety car called out, its wait for the head, the lucky dog, the cars leaving and rejoining the queue
   by the pit lane, who follows whom. Joins and the lap counts happen at the line (line_event, sc_line_event). */
static void yellow_tick(double clock) {
    int i, st = g_yel.state;
    if (st != g_yel_prev) {
        yel_change(g_yel_prev, st, clock);
        g_yel_prev = st;
    }
    /* The frozen order's upkeep: a car gone or in the pit lane leaves it (sub_48A3B0). */
    if (g_frz_n > 0) frz_upkeep();
    if (!g_yel_track) return;
    /* Out under the caution (states 1 to 4) once the leader is between SafetyCarReleaseDist of its lap (AIW distance,
       not cut at the line). */
    if (st >= 1 && st <= 4 && !g_lead.on && g_race.race && !g_sc_remote) {
        int lead = leader_e(), sec;
        float lpt[3];
        const float *lp = lead == FORM_PLAYER ? (g_player_on ? g_pl_x : 0) : lpt;
        if (lead != FORM_PLAYER) bot_point(&g_bot[lead], lpt);
        int lw = lead == FORM_PLAYER ? (lp ? nearest_branch(lp[0], lp[2], -1) : -1) : g_bot[lead].wp;
        if (lp && lw >= 0) {
            float s = lap_s(lw, lp, &sec), L = lap_len();
            if (s > g_sc_rel[0] * L && s < g_sc_rel[1] * L) {
                if (!g_lead.shown) {
                    sc_park_home();
                    sc_bot()->tsec = 1;
                }
                sc_activate(0, 0);
            }
        }
    }
    /* The wait ends when the head of the queue is within -50..30 m of it (the gap along the lap, or the 3D gap along the
       head's waypoint within 50 m). */
    if (g_lead.on && g_lead.wait && !g_sc_remote) {
        int h = g_file_n[1] > 0 ? g_file[1][0] : (g_file_n[0] > 0 ? g_file[0][0] : -3);
        if (h != -3 && ent_ok(h)) {
            Bot *sc = sc_bot();
            float hp[3], sp[3];
            int hw, sec;
            float L, g;
            ent_point(h, hp);
            bot_point(sc, sp);
            hw = h == FORM_PLAYER ? nearest_branch(hp[0], hp[2], -1) : g_bot[h].wp;
            L = lap_len();
            g = bot_lap_s(sc, &sec) - lap_s(hw, hp, &sec);
            TrackPoint p, q;
            while (g > 0.5f * L) g -= L;
            while (g < -0.5f * L) g += L;
            if (fabsf(g) < 50.0f && hw >= 0 && wp_line(hw, &p) && p.next >= 0 && wp_line(p.next, &q)) {
                float dx = q.x - p.x, dz = q.z - p.z, l = sqrtf(dx * dx + dz * dz);
                if (l > 1.0e-3f) g = ((sp[0] - hp[0]) * dx + (sp[2] - hp[2]) * dz) / l;
            }
            if (g >= -50.0f && g < 30.0f) g_lead.wait = 0;
        }
    }
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        int back;
        if (!b->car || b->state == ST_GARAGE) {
            if (b->yq) file_drop(i);
            continue;
        }
        back = b->state == ST_TRACK && b->yst_prev != ST_TRACK;
        b->yst_prev = b->state;
        if (b->yq && (b->state != ST_TRACK || b->retired || b->finished)) {
            file_drop(i);
            if (b->yel != 14 || b->state != ST_TRACK) b->yel = 0;
        }
        if (b->lucky && b->state == ST_TRACK && b->speed > 1.25f * g_vf && g_lead.on) {
            /* The safety car moves to the outside line for 2 s when the lucky dog comes up within 40 m. */
            float gap = sc_bot()->fx - b->fx;
            if (gap > 0 && gap < 40.0f) g_lead.side_until = CLK24(clock + 2.0f);
        }
        if (back && st >= 2 && st <= 5 && !b->retired && !b->finished) {
            /* Out of the pits under the caution: the tail of the queue without status 10, one lap down on the counter
               when it comes out 200 m or more ahead of the safety car in lap distance (both in the safety car's lap,
               not brought back to +-L/2: a car 1100 m "ahead" across the line is 1300 m behind, in the same lap). */
            int sec;
            float L = lap_len(), g = bot_lap_s(b, &sec) - bot_lap_s(sc_bot(), &sec);
            b->flaps = (g_lead.on && g >= 200.0f) ? -1 : 0;
            b->fx = (float)b->flaps * L + b->fprog;
            if (b->ystat == 10) b->ystat = 0;
            yel_join(i, clock, 0);
        }
        if (b->yahead && !b->keep_file) b->yahead = 0;
        if (b->yahead && g_pl_ystat == 9 && g_player_on && g_fpl.x > b->fx + 1.0f) {
            /* The player passed this car before the line: the side, in the waypoint's lateral axis. */
            TrackPoint p;
            int w = nearest_branch(g_pl_x[0], g_pl_x[2], 0);
            float side = 0, bp[3];
            bot_point(b, bp);
            if (w >= 0 && wp_line(w, &p)) side = point_lat(&p, g_pl_x) - point_lat(&p, bp);
            g_pl_passes |= side >= 0 ? 1 : 2;
            g_pl_side = side;
            b->yahead = 0;
        }
    }
    if (!g_player_on && g_fpl.on) {
        /* In the pits (or out of the car): out of the queue, back at its tail on the track. */
        file_drop(FORM_PLAYER);
    }
    if (g_restart_head != -3 && !g_restart_crossed) {
        int e = g_restart_head;
        if (e != FORM_PLAYER && (e < 0 || e >= g_count)) g_restart_crossed = 1;
    }
    if (st >= 1 && st <= 5 && fabsf(CLK24(g_follow_t - clock)) >= 1.0f) {
        g_follow_t = clock;
        form_follow(clock);
    }
    /* The watch stops once the caution is over and nobody is left before the line. */
    if (st == 0 && g_pl_ystat != 9) {
        int left = 0;
        for (i = 0; i < g_count; i++) left |= g_bot[i].ystat == 9;
        if (!left) g_yel_track = 0;
    }
}

/* Modes 21 and 22 at each tick (sub_42C020): 21 asks the outside line 9, 22 the inside line 7 off the lane, with a 5 s
   fade, forced after 5 s refused; in mode 21 above 1.5 Vf, a full-width mark at its speed for 0.5 s. Then the file
   decides the mode of the next tick (the second file, the single file of a caution: 21; the first file of a
   double-file restart or a queued car in no file: 22); the anti-contact rule of this tick's traffic may still make it
   22. */
static void yel_drive(Bot *b, int self) {
    TrackPoint p;
    int want = b->yel == 21 ? 9 : 7;
    if (b->state == ST_TRACK && b->line != want && b->fade_w <= 0 && b->wp >= 0 && wp_line(b->wp, &p) && p.branch == 0)
        line_request(b, want, 0.005f);
    if (b->yel == 21 && b->speed > 1.5f * g_vf) post_full(b, self, 0.5f);
    b->yel = (b->yq && b->ffile == 1) ? 21 : 22;
    /* Then, with no caution (state 0), or still queued (status 10) when the restart's green is given (state 6): mode 7,
       the file kept to the line, on the outside line 9 from the second file, else the inside line 7, offset 0
       (sub_42C020). */
    if (g_yel.state == 0 || (b->ystat == 10 && g_yel.state == 6)) {
        b->yel = 0;
        b->keep_file = 1;
        b->fline = b->ffile == 1 ? 9 : 7;
        b->off1 = 0;
    }
}

void ai_set_yellow(const AiYellow *y) {
    if (y) g_yel = *y;
}

static void yellow_fill(AiYellowInfo *out);

void ai_yellow_info(AiYellowInfo *out) {
    yellow_fill(out);
    if (out) g_pl_passes = 0;
}

void ai_yellow_info_peek(AiYellowInfo *out) {
    yellow_fill(out);
}

int ai_lead_debug(char *out, size_t cap) {
    const Bot *b = sc_bot();
    if (!out || !cap) return 0;
    snprintf(out, cap, "sc on=%d sh=%d pk=%d wt=%d wp=%d st=%d out=%d ln=%d v=%.1f x=%.2f z=%.2f fx=%.0f ts=%d yl=%d ref=%d/%d pit=%d A=%.0f B=%.0f "
             "thr=%.2f brk=%.2f L0=%.1f H=%.1f cl=%.2f lat=%.2f mc=%d rr=%d/%.0f/%d fm=%d ts=%.1f off=%d rc=%d bw=%d le=%d tb=%d sw=%d",
             g_lead.on, g_lead.shown, g_lead.parked, g_lead.wait, b->wp, b->state, b->outbound, b->line, b->speed, b->pos[0], b->pos[2],
             b->fx, b->tsec, g_lead.ylaps, sc_at_ref(), sc_ref_extra(), g_lead.want_pit, b->cap_a, b->cap_b, b->thr_out, b->brake, b->l0,
             b->margin_h, b->lam_car, b->lam_line, b->mech, g_rr_why, g_rr_s, g_rr_calls, g_form, g_clock - g_ts, g_sc_off, b->rec, b->want_pit, lane_entry(), b->to_box, b->stop_wp);
    return 1;
}

static void yellow_fill(AiYellowInfo *out) {
    int lead = leader_e(), head;
    TrackPoint p;
    if (!out) return;
    memset(out, 0, sizeof(*out));
    head = g_file_n[1] > 0 ? g_file[1][0] : (g_file_n[0] > 0 ? g_file[0][0] : -3);
    out->queued = g_file_n[0] + g_file_n[1];
    out->leader_in = lead == FORM_PLAYER ? g_pl_ystat == 10 : (g_bot[lead].ystat == 10 || g_bot[lead].yq);
    out->leader_laps = g_yel_track ? ent_flaps(lead) : 0;
    out->head_laps = head != -3 ? ent_flaps(head) : 0;
    out->sc_on = g_lead.on;
    out->sc_shown = g_lead.shown;
    out->sc_parked = g_lead.parked || !g_lead.shown;
    out->sc_in_lane = g_lead.shown && sc_bot()->wp >= 0 && wp_line(sc_bot()->wp, &p) && p.branch != 0;
    out->sc_laps = g_lead.ylaps;
    out->sc_at_ref = sc_at_ref();
    out->sc_ref_extra = sc_ref_extra();
    out->ready = g_yel.state == 5 && roll_ready(g_clock_s);
    out->restart_crossed = g_yel_prev == 6 && (g_restart_head == -3 || g_restart_crossed);
    out->player_in = g_fpl.on;
    out->player_follow = g_fpl.on ? g_fpl.follow : -1;
    out->player_rank = g_fpl.on ? g_fpl.rank : -1;
    out->player_file = g_fpl.on ? g_fpl.file : -1;
    out->player_status = g_pl_ystat;
    out->passes = g_pl_passes;
}

/* Longest line: the player goes to the tail of the queue. */
void ai_yellow_to_tail(void) {
    if (!g_fpl.on) return;
    file_drop(FORM_PLAYER);
    yel_join(FORM_PLAYER, g_clock_s, 1);
}

/* A disqualified player leaves its queue (sub_467D60 -> sub_482250 as landmarks). */
void ai_player_queue_leave(void) {
    if (g_fpl.on) file_drop(FORM_PLAYER);
    g_pl_ystat = 0;
}

/* The player's lap-open mark (spec_classement 3): 0 not yet in a race, 1 open, 2 a timed lap under way. */
int ai_player_mark(void) {
    return g_fpl.mark;
}

/* A cut track or the pits entered outside a race: a timed lap (mark 2) is open only (1), sub_46B7D0 / sub_467F20. */
void ai_player_lap_spoil(int any) {
    if (any ? g_fpl.mark != 0 : g_fpl.mark == 2) g_fpl.mark = 1;
}

void ai_player_followable(int on) {
    g_pl_followable = on != 0;
}

static void wp_base(const TrackPoint *p, float c[3]);

/* The point's direction (its +0xF0, sub_4327A0 at the AIW's load): wp_pos of its next point less its own, unit; a point
   with no next, or its own next, takes its previous point's; (0, 0, 0) with neither. */
static void wp_dir(int w, const TrackPoint *p, float u[3]) {
    TrackPoint q, r;
    float a[3], b[3], d[3], l;
    int k;
    u[0] = u[1] = u[2] = 0;
    if (p->next >= 0 && p->next != w && wp_line(p->next, &q)) {
        wp_base(p, a);
        wp_base(&q, b);
    } else if (p->prev >= 0 && wp_line(p->prev, &r) && r.next >= 0 && r.next != p->prev && wp_line(r.next, &q)) {
        wp_base(&r, a);
        wp_base(&q, b);
    } else {
        return;
    }
    for (k = 0; k < 3; k++) d[k] = b[k] - a[k];
    l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 0)
        for (k = 0; k < 3; k++) u[k] = d[k] / l;
}

static float wrap_half(float d, float L) {
    while (d > 0.5f * L) d -= L;
    while (d < -0.5f * L) d += L;
    return d;
}

/* An entity of the files for the queue view: an AI car, or the safety car for -2 when it leads. */
static int qv_ent(int e, const float **pos, const float **vel, float *s, float *r, int *n, float *v) {
    const Bot *b;
    if (e >= 0 && e < g_count) b = &g_bot[e];
    else if (e == -2 && g_lead.on) b = sc_bot();
    else return 0;
    if (!b->car || b->wp < 0) return 0;
    /* Its place: its CG as the tick pulled it (bot_point). */
    *pos = b->cgw;
    *vel = b->vel;
    *s = b->fprog;
    *r = bot_lap_s(b, 0);
    *n = e == -2 ? 0 : b->flaps;
    *v = b->speed;
    return 1;
}

int ai_queue_view(int force, AiQueueView *o) {
    float L = lap_len(), u[3] = {0, 0, 0}, c[3], *pj = g_pl_tx;
    const float *pf = 0, *vf = 0;
    TrackPoint wpj;
    int f, h, wj, nf = 0;
    memset(o, 0, sizeof(*o));
    o->follow = -1;
    o->in = g_fpl.on;
    o->file = g_fpl.on ? g_fpl.file : -1;
    o->last = g_fpl.on && g_fpl.file >= 0 && g_fpl.rank == g_file_n[g_fpl.file] - 1;
    o->file0 = g_file_n[0] > 0;
    o->sc_on = g_lead.on;
    o->sc_out_t = g_sc_out_t;
    o->L = L;
    o->nj = g_fpl.flaps;
    o->sJ = g_fpl.prog;
    wj = nearest_branch(pj[0], pj[2], -1);
    if (wj < 0 || !wp_line(wj, &wpj)) return 0;
    o->rJ = lap_s(wj, pj, 0);
    /* The player's point: wp_pos, wp_perp, its direction (+0xF0), the road. */
    wp_base(&wpj, c);
    wp_dir(wj, &wpj, u);
    o->wl = wpj.width_l;
    o->wr = wpj.width_r;
    o->lamJ = (pj[0] - c[0]) * wpj.px + (pj[1] - c[1]) * wpj.py + (pj[2] - c[2]) * wpj.pz;
    o->muJ = (pj[0] - c[0]) * u[0] + (pj[1] - c[1]) * u[1] + (pj[2] - c[2]) * u[2];
    /* The general head: the second file's (the game's +0x348), else the first's. */
    h = g_file_n[1] > 0 ? g_file[1][0] : g_file_n[0] > 0 ? g_file[0][0] : -3;
    if (h == FORM_PLAYER) {
        o->head_ok = o->head_me = 1;
    } else if (h != -3 && ent_ok(h)) {
        float hp[3];
        int hw;
        ent_point(h, hp);
        hw = nearest_branch(hp[0], hp[2], -1);
        if (hw >= 0) {
            o->head_ok = 1;
            o->head_gap = wrap_half(lap_s(hw, hp, 0) - o->rJ, L);
        }
    }
    f = force != -9 ? force : (g_fpl.on ? g_fpl.follow : -1);
    if (f == -2 && !g_lead.on) {
        o->follow = -2;
        return 1;
    }
    if (!qv_ent(f, &pf, &vf, &o->sF, &o->rF, &nf, &o->vF)) return 1;
    o->follow = f;
    o->have_f = 1;
    o->f_crossed = f >= 0 && g_bot[f].ystat != 9 && g_bot[f].ystat != 10;
    o->dn = o->nj - nf;
    /* Within 20 m on the lap, F is taken where it stands along the player's point. */
    {
        float e = wrap_half(o->sF - o->sJ, L);
        if (fabsf(e) < 20.0f) o->sF = o->sF - e + (pf[0] - pj[0]) * u[0] + (pf[1] - pj[1]) * u[1] + (pf[2] - pj[2]) * u[2];
    }
    /* R: the car F follows + 5 m, the safety car + 5 m when F heads the file behind it, else F + 15 m. */
    {
        int f2 = f >= 0 ? g_bot[f].follow : -1;
        const float *p2, *v2;
        float s2, r2, sp2;
        int n2;
        if (f2 >= 0 && qv_ent(f2, &p2, &v2, &s2, &r2, &n2, &sp2)) o->R = r2 + 5.0f;
        else if (f2 == -2 && g_lead.on && qv_ent(-2, &p2, &v2, &s2, &r2, &n2, &sp2)) o->R = r2 + 5.0f;
        else o->R = o->sF + 15.0f;
    }
    /* PassingBeforeLine's frame (the player's point) and the mean speed of the others along it, weighted by the inverse
       of their distance to the player (1 m at least), F left out. */
    o->lamF = (pf[0] - c[0]) * wpj.px + (pf[1] - c[1]) * wpj.py + (pf[2] - c[2]) * wpj.pz;
    o->muF = (pf[0] - c[0]) * u[0] + (pf[1] - c[1]) * u[1] + (pf[2] - c[2]) * u[2];
    o->vF_u = vf[0] * u[0] + vf[1] * u[1] + vf[2] * u[2];
    {
        float ws = 0, sum = 0;
        int i;
        for (i = 0; i < g_count; i++) {
            const Bot *b = &g_bot[i];
            float dx, dy, dz, d, w;
            if (i == f || !b->car || b->booted) continue;
            dx = b->pos[0] - pj[0];
            dy = b->pos[1] - pj[1];
            dz = b->pos[2] - pj[2];
            d = sqrtf(dx * dx + dy * dy + dz * dz);
            w = 1.0f / (d > 1.0f ? d : 1.0f);
            ws += w;
            sum += w * (b->vel[0] * u[0] + b->vel[1] * u[1] + b->vel[2] * u[2]);
        }
        o->mean_ok = ws != 0;
        o->vmean_u = o->mean_ok ? sum / ws : 0;
    }
    return 1;
}

/* Lucky dog: out of the queue and one off its counter; it passes the safety car and takes the tail at its next line. */
void ai_lucky_dog(int index) {
    Bot *b;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    if (b->yq) file_drop(index);
    b->yel = 0;
    b->lucky = 1;
    b->flaps--;
    b->fx -= lap_len();
}

/* Speed along the track at waypoint w, the profile speed there and the angle between the nose and the track. */
static void incident_fill(int w, const float pos[3], const float rot[9], const float vel[3], AiIncident *o) {
    TrackPoint p, q;
    float sx = 0, sz = -1.0f, sl, nx = -rot[6], nz = -rot[8], nl, c, lat, out;
    if (!wp_line(w, &p)) return;
    o->where = p.branch == 0 ? 1 : 2;
    /* Off the road: more than 2 m past the road edge on the side the car is (positive latitudes on the right). */
    lat = point_lat(&p, pos);
    out = lat >= 0 ? lat - p.width_r : -lat - p.width_l;
    o->off_road = (p.width_l > 0.5f || p.width_r > 0.5f) && out > 2.0f;
    /* The car's z axis points to its rear: a speed along it is a spin or a reverse. rot[4] is the up axis' height. */
    o->back_v = vel[0] * rot[6] + vel[1] * rot[7] + vel[2] * rot[8];
    o->crippled = rot[4] < 0.5f;
    if (p.next >= 0 && wp_line(p.next, &q)) {
        sx = q.x - p.x;
        sz = q.z - p.z;
    }
    sl = sqrtf(sx * sx + sz * sz);
    if (sl > 1.0e-3f) {
        sx /= sl;
        sz /= sl;
    }
    o->v_along = vel[0] * sx + vel[2] * sz;
    o->v_wp = p.branch == 0 ? ((AV->lim && w < AV->lim_n) ? AV->lim[w] : AV->top) : g_pit_ms;
    nl = sqrtf(nx * nx + nz * nz);
    c = nl > 1.0e-3f ? (nx * sx + nz * sz) / nl : 1.0f;
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    o->heading = sim_acosf(c);
    o->lap_dist = lap_s(w, pos, 0);
}

int ai_incident(int index, AiIncident *o) {
    const Bot *b;
    if (!o) return 0;
    memset(o, 0, sizeof(*o));
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    o->retired = b->retired != 0;
    if (!b->car || b->wp < 0 || b->state == ST_GARAGE || b->state == ST_STOP || b->state == ST_GRID || b->finished) return 1;
    /* The stall area (stopping, leaving it) is the stall's weight in race.c. */
    if (b->state == ST_PIT && (b->stall_brake || b->exit_phase || b->leaving || b->force_on)) return 1;
    {
        /* At its place (the object's position), like the player's (race.c). */
        float bp[3];
        bot_point(b, bp);
        incident_fill(b->wp, bp, b->rot, b->vel, o);
    }
    o->crippled = o->crippled || b->rpm < 95.49297f || b->eng_dead || b->wheels_off > 0;
    return 1;
}

int ai_incident_at(const float pos[3], const float rot[9], const float vel[3], AiIncident *o) {
    int w;
    if (!o) return 0;
    memset(o, 0, sizeof(*o));
    w = nearest_any(pos[0], pos[2]);
    if (w < 0) return 0;
    incident_fill(w, pos, rot, vel, o);
    return 1;
}

/* The blue flag's look at the field (spec_penalites 3.4, sub_46B7D0 as a landmark), the player's side in race.c. Every
   AI car within R horizontally: the gap d = (r_player - the player's car length) - r_other on the raw lap distances
   (wp_score and the projection), the other's taken L back when past the player's. A car d >= R away (far behind, or
   ahead) gets its bit; one in the lane or under 5 m/s is passed over; under tau on t = d / (mean of the two speeds) it
   shows the flag, unless the flag was not shown and its bit is set; at over tau + 0.18 s its bit goes. A race wants a
   car placed better with more laps or in another timing sector; other sessions a car on a timed lap (mark 2) while the
   player is not, the player faster than 0.4 x the profile there. Returns the nearest car showing it, -1 none. */
int ai_blue_flag(const AiBlue *in) {
    float L = lap_len(), mine, best = 1.0e30f, r2 = in->radius * in->radius;
    int i, car = -1, w = nearest_branch(in->pos[0], in->pos[2], -1);
    if (w < 0) return -1;
    mine = lap_s(w, in->pos, 0);
    for (i = 0; i < g_count; i++) {
        const Bot *b = &g_bot[i];
        unsigned char *by = &in->bits[i >> 3], bit = (unsigned char)(1u << (i & 7));
        float dx, dz, o, d, t, bp[3];
        TrackPoint p;
        if (!b->car || b->booted) continue;
        /* Both cars at their place (the objects' positions). */
        bot_point(b, bp);
        dx = bp[0] - in->pos[0];
        dz = bp[2] - in->pos[2];
        if (dx * dx + dz * dz >= r2) continue;
        o = bot_lap_s(b, 0);
        if (mine < o) o -= L;
        d = (mine - in->len) - o;
        if (!(in->radius > d)) {
            *by |= bit;
            continue;
        }
        if (b->state != ST_TRACK || (wp_line(b->wp, &p) && p.branch != 0) || b->speed < 5.0f) continue;
        t = d / ((b->speed + in->speed) * 0.5f);
        if (in->tau <= t) {
            if (in->tau + 0.18f < t) *by &= (unsigned char)~bit;
            continue;
        }
        if (!in->shown && (*by & bit)) continue;
        if (in->race) {
            if (g_place[i] <= 0 || g_place[i] >= in->place || (b->laps <= in->laps && b->tsec == in->tsec)) continue;
        } else if (in->mark == 2 || b->mark != 2 || !(in->speed > 0.4f * in->v_prof)) {
            continue;
        }
        if (d < best) {
            best = d;
            car = i;
        }
    }
    return car;
}

/* The player's car on the AIW for the steward (spec_penalites 3.2, 3.3): its waypoint (the nearest point, as its
   timing), the lateral offset from wp_pos along wp_perp (3D), the cut limits, the direction to the next line point, the
   step to the next wp_pos, the AIW sector and branch, the reference time there and the reference profile's speed. */
static float *g_ref_v, *g_ref_t; /* the player's reference profile (waypoint +0xD4) and its times (+0xD8) */
static int g_ref_n;
static float g_ref_lap;          /* the AIW's reference lap time (+0x1B8): the longest time of branch 0 */

static void wp_base(const TrackPoint *p, float c[3]) {
    c[0] = p->x - p->px * p->dry;
    c[1] = p->y - p->py * p->dry;
    c[2] = p->z - p->pz * p->dry;
}

/* A waypoint for the remote cars' path (ai_path_at): wp_pos, the unit direction to the next one's wp_pos and that step's
   length, wp_normal; 0 without a next point. */
static int path_wp(int i, float c[3], float dir[3], float *len, float up[3], TrackPoint *p) {
    TrackPoint n;
    float d[3], l;
    int k;
    if (i < 0 || !track_line(i, p) || p->next < 0 || !track_line(p->next, &n)) return 0;
    wp_base(p, c);
    wp_base(&n, d);
    for (k = 0; k < 3; k++) d[k] -= c[k];
    l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(l > 1.0e-4f)) return 0;
    for (k = 0; k < 3; k++) dir[k] = d[k] / l;
    *len = l;
    up[0] = p->nx, up[1] = p->ny, up[2] = p->nz;
    return 1;
}

/* A waypoint's path velocity (sub_5BFC60): the unit chord from point a to point b times its reference profile's speed
   (+0xD4); 0 when the chord is nil. */
static void path_chord(int a, int b, float speed, float out[3]) {
    TrackPoint pa, pb;
    float ca[3], cb[3], l;
    int k;
    memset(out, 0, 3 * sizeof(float));
    if (a < 0 || b < 0 || !track_line(a, &pa) || !track_line(b, &pb)) return;
    wp_base(&pa, ca);
    wp_base(&pb, cb);
    for (k = 0; k < 3; k++) cb[k] -= ca[k];
    l = sqrtf(cb[0] * cb[0] + cb[1] * cb[1] + cb[2] * cb[2]);
    if (!(l > 1.0e-4f)) return;
    for (k = 0; k < 3; k++) out[k] = cb[k] / l * speed;
}

int ai_path_at(const float pos[3], int *hint, float vel[3], float up[3]) {
    TrackPoint p, q;
    float c[3], dir[3], len = 0, u[3], cn[3], dn[3], ln, un[3], s, f, va[3], vb[3], sa, sb;
    int i = hint ? *hint : -1, guard, k;
    if (!g_ref_v || g_ref_n <= 0) return 0;
    if (!path_wp(i, c, dir, &len, u, &p)) {
        i = track_nearest_wp(pos, -1, 0);
        if (!path_wp(i, c, dir, &len, u, &p)) return 0;
    }
    /* Back while the place is behind the waypoint, then on while it is past its step. */
    s = (pos[0] - c[0]) * dir[0] + (pos[1] - c[1]) * dir[1] + (pos[2] - c[2]) * dir[2];
    for (guard = 0; s < 0 && guard < 64; guard++) {
        int j = p.prev;
        float s2;
        if (j < 0 || j == i || !path_wp(j, cn, dn, &ln, un, &q)) break;
        s2 = (pos[0] - cn[0]) * dn[0] + (pos[1] - cn[1]) * dn[1] + (pos[2] - cn[2]) * dn[2];
        i = j, p = q, len = ln, s = s2;
        memcpy(c, cn, sizeof(c));
        memcpy(dir, dn, sizeof(dir));
        memcpy(u, un, sizeof(u));
        if (!(s2 < 0)) break;
    }
    for (guard = 0; s > len && guard < 64; guard++) {
        int j = p.next;
        if (j < 0 || !path_wp(j, cn, dn, &ln, un, &q)) break;
        i = j, p = q, len = ln;
        s = (pos[0] - cn[0]) * dn[0] + (pos[1] - cn[1]) * dn[1] + (pos[2] - cn[2]) * dn[2];
        memcpy(c, cn, sizeof(c));
        memcpy(dir, dn, sizeof(dir));
        memcpy(u, un, sizeof(u));
    }
    f = len > 0 ? s / len : 0;
    if (f < 0) f = 0;
    if (f > 1.0f) f = 1.0f;
    if (!track_line(p.next, &q)) return 0;
    sa = i < g_ref_n ? g_ref_v[i] : 0;
    sb = p.next < g_ref_n ? g_ref_v[p.next] : 0;
    /* The waypoint's chord from its previous point to its next one; the next one's from the waypoint to the one after. */
    path_chord(p.prev >= 0 ? p.prev : i, p.next, sa, va);
    path_chord(i, q.next >= 0 ? q.next : p.next, sb, vb);
    for (k = 0; k < 3; k++) vel[k] = va[k] + (vb[k] - va[k]) * f;
    un[0] = q.nx, un[1] = q.ny, un[2] = q.nz;
    for (k = 0; k < 3; k++) up[k] = u[k] + (un[k] - u[k]) * f;
    if (hint) *hint = i;
    return 1;
}

/* The reference time at pos (sub_595B50): the point's, its previous' and its next's times, a lap off on the far side of
   the line for a car in timing sector 0 or 2, interpolated along the previous-next chord. */
static float ref_time_at(int w, const float pos[3], int tsec) {
    TrackPoint W, P, N;
    float cw[3], cp[3], cn[3], u[3], l, a, b, tw, tp, tn, T = g_ref_lap;
    int k;
    if (!g_ref_t || w < 0 || w >= g_ref_n || !wp_line(w, &W)) return -1.0f;
    if (W.prev < 0 || W.next < 0 || W.prev >= g_ref_n || W.next >= g_ref_n || !wp_line(W.prev, &P) || !wp_line(W.next, &N)) return g_ref_t[w];
    tw = g_ref_t[w];
    tp = g_ref_t[W.prev];
    tn = g_ref_t[W.next];
    if (tsec == 0) {
        if (aiw_sector(w, &W) == 2) tw -= T;
        if (aiw_sector(W.prev, &P) == 2) tp -= T;
        if (aiw_sector(W.next, &N) == 2) tn -= T;
    } else if (tsec == 2) {
        if (aiw_sector(w, &W) == 0) tw += T;
        if (aiw_sector(W.prev, &P) == 0) tp += T;
        if (aiw_sector(W.next, &N) == 0) tn += T;
    }
    wp_base(&W, cw);
    wp_base(&P, cp);
    wp_base(&N, cn);
    for (k = 0; k < 3; k++) u[k] = cn[k] - cp[k];
    l = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!(l > 0)) return tw;
    for (k = 0; k < 3; k++) u[k] /= l;
    a = (cw[0] - cp[0]) * u[0] + (cw[1] - cp[1]) * u[1] + (cw[2] - cp[2]) * u[2];
    b = (pos[0] - cp[0]) * u[0] + (pos[1] - cp[1]) * u[1] + (pos[2] - cp[2]) * u[2];
    if (!(b > 0)) return tp;
    if (b < a) return tp + (tw - tp) * (b / a);
    if (b >= l) return tn;
    return tw + (tn - tw) * ((b - a) / (l - a));
}

int ai_track_here(const float pos[3], int tsec, AiTrackHere *o) {
    TrackPoint p, q;
    float c[3], cn[3];
    int w, k;
    memset(o, 0, sizeof(*o));
    o->wp = -1;
    o->ref_t = -1.0f;
    w = nearest_branch(pos[0], pos[2], -1);
    if (w < 0 || !wp_line(w, &p)) return 0;
    o->wp = w;
    o->branch = p.branch;
    o->sector = aiw_sector(w, &p);
    wp_base(&p, c);
    o->lat = (pos[0] - c[0]) * p.px + (pos[1] - c[1]) * p.py + (pos[2] - c[2]) * p.pz;
    o->road_l = p.width_l;
    o->road_r = p.width_r;
    o->cut_l = p.cut_l;
    o->cut_r = p.cut_r;
    if (p.next >= 0 && wp_line(p.next, &q)) {
        wp_base(&q, cn);
        for (k = 0; k < 3; k++) o->to_next[k] = cn[k] - c[k];
    }
    wp_dir(w, &p, o->dir);
    o->ref_t = ref_time_at(w, pos, tsec);
    o->v_prof = g_ref_v && w < g_ref_n ? g_ref_v[w] : 0;
    return 1;
}

float ai_ref_lap(void) {
    return g_ref_lap;
}

/* Steps 3 and 4 of the player's reference profile (spec_speed 3.2, spec_penalites 3.2.1) from the backward pass in v:
   the forward pass with the acceleration of each earlier point, then the times, each point's the previous one's plus
   the 3D step over the mean of the two speeds; a point nearer the start of the lap than its previous one starts again
   from its own lap distance. The reference lap is the longest time of branch 0. */
static void ref_build(const float *v_back, int n) {
    int i;
    free(g_ref_v);
    free(g_ref_t);
    g_ref_v = xmalloc(sizeof(float) * (size_t)n);
    g_ref_t = xmalloc(sizeof(float) * (size_t)n);
    g_ref_n = n;
    g_ref_lap = 0;
    memcpy(g_ref_v, v_back, sizeof(float) * (size_t)n);
    for (i = 0; i < n; i++) {
        int cur = i, guard = 0;
        while (guard++ < n) {
            TrackPoint p, q;
            int nxt;
            float v, ds, a0, vm, a1, vn;
            if (!wp_line(cur, &p) || p.next < 0 || p.next >= n) break;
            nxt = p.next;
            if (!wp_line(nxt, &q) || q.prev != cur) break;
            v = g_ref_v[cur];
            ds = g_len3[cur];
            if (!(v > 0.1f) || !(ds > 0.01f)) break;
            a0 = accel_at(v, g_kap[0][cur], cur);
            vm = v + 0.5f * a0 * ds / v;
            if (!(vm > 0.1f)) break;
            a1 = accel_at(vm, g_kap[0][cur], cur);
            vn = v + a1 * ds / vm;
            if (!(vn > 0) || vn >= g_ref_v[nxt]) break;
            g_ref_v[nxt] = vn;
            cur = nxt;
        }
    }
    for (i = 0; i < n; i++) g_ref_t[i] = -1.0f;
    for (i = 0; i < n; i++) {
        int cur = i, guard = 0;
        while (cur >= 0 && cur < n && guard++ <= n) {
            TrackPoint p, a;
            float avg;
            if (g_ref_t[cur] >= 0 || !wp_line(cur, &p) || p.prev < 0 || p.prev >= n || !wp_line(p.prev, &a)) break;
            avg = 0.5f * (g_ref_v[p.prev] + g_ref_v[cur]);
            if (aiw_score(p.prev, &a) <= aiw_score(cur, &p)) {
                float dx = p.x - a.x, dy = p.y - a.y, dz = p.z - a.z, t;
                if (g_ref_t[p.prev] < 0) break;
                t = g_ref_t[p.prev];
                if (avg > 0) t += sqrtf(dx * dx + dy * dy + dz * dz) / avg;
                g_ref_t[cur] = t;
                if (p.branch == 0 && g_ref_lap < t) g_ref_lap = t;
            } else {
                g_ref_t[cur] = avg > 0 ? aiw_score(cur, &p) / avg : 0;
            }
            cur = p.next;
        }
    }
}

static int spin_passes(void) {
    PhysProbe pr;
    float w;
    int n = AV->passes > 0 ? AV->passes : 1;
    phys_probe(&pr);
    w = sqrtf(pr.local_rot[0] * pr.local_rot[0] + pr.local_rot[1] * pr.local_rot[1] + pr.local_rot[2] * pr.local_rot[2]);
    if (AV->spin > 0 && w > AV->spin) n += 1;
    return n;
}

/* Four windows, one of them at random, once the cooldown has passed.
   Default mistakes of 0 never arms one. Composure scales only the wait. */
static void arm_mistake(Bot *b) {
    float scale, span;
    int which;
    /* None while learning (sub_42D0F0 tests byte_74B4B8 first). */
    if (g_learning || !(g_mistakes > 0.01f) || b == &g_bot[PL_ID]) return;
    /* A session's first mistake waits 0..29 s plus 30 / AI Mistakes. */
    if (!b->mistake_armed) {
        /* The placement's schedule (sub_4304B0): the wait stored as a float, then the session's double + the wait at
           53 bits. */
        float wait = (float)(game_rand() % 30) + 30.0f / g_mistakes;
        b->mistake_armed = 1;
        b->mistake_next = g_clock_s + wait;
        return;
    }
    if (!(g_clock > b->mistake_next)) return;
    scale = g_mistakes >= 1.0f ? g_mistakes : 1.0f;
    span = (float)(game_rand() % 500) * 0.01f;
    which = game_rand() % 4;
    if (which == 0) b->shove_until = g_clock + scale * 0.75f;
    else if (which == 1) b->margin_until = g_clock + scale * span;
    else if (which == 2) b->half_thr_until = g_clock + scale * span;
    else b->half_brk_until = g_clock + scale * span;
    b->mistake_next = g_clock + (((float)(game_rand() % 25 + 1) * b->composure * 0.06f) + 50.0f) / g_mistakes;
}

/* 0.7 on the weaker of two values, 0.3 on the other. */
static float axle_mix(float a, float b) {
    return a < b ? a * 0.7f + b * 0.3f : b * 0.7f + a * 0.3f;
}

/* The 50 N lock (sub_426D90 at 0x426E68, at every tick of the pedals' block, before the passes of B and A and whatever
   the placement's second): the least of the four wheels' loads under 50 N sets the deadline +0x3E6C to the tick's clock
   + 5 dt, the slip reaction frozen while the clock is at or below it (slip_reaction); a placement sets it to -1
   (sub_4304B0). The clock of the tick 5 dt later is that deadline (0.125 s is a whole number of the float clock's steps,
   the float dt x 5 rounds to it): the game freezes the detecting tick and the five after it. Until 27 November 2026 the
   port froze the detecting tick and the four after it (a count of 5 steps), and only from the placement's second on. */
static void slip_freeze_mark(Bot *b, float dt) {
    float fz[4];
    int k;
    phys_wheel_load(fz);
    for (k = 0; k < 4; k++) {
        if (fz[k] < 50.0f) {
            b->slip_until = g_clock + dt * 5.0f;
            break;
        }
    }
}

/* Throttle against tyre slip, after the two pedal passes. With F, R the front and rear grip blends
   and U the front tyre use blend (at most 1):
   - oversteer (R under 0.9 above 12 m/s): the throttle moves toward the holding throttle, all the
     way when F is under 0.75, else by (1 - R/0.9);
   - front prediction P = 1 - dU V / Rp (dU the rise of U since the last step): with P >= U above
     10 m/s the throttle is scaled by F^2, and again by F^2 when that is under the ceiling, which then
     takes the value; with P < U and U rising, the throttle drops by 5 min(V/60, 1)(P - U), twice
     when under the ceiling;
   - the ceiling caps the throttle and climbs each step by (1 - U) Rt / V, held to 0.02..1.
   A wheel under 50 N freezes the oversteer, the front-wheel drive's cut and the prediction (slip_freeze_mark). */
static void slip_reaction(Bot *b, float *thr) {
    AiVeh *const AV = veh_sel(b);
    float g[4], u[4], F, R, Ur, U, V = b->speed, d;
    int frozen;
    phys_wheel_grip(g);
    phys_wheel_use(u);
    F = axle_mix(g[0], g[1]);
    R = axle_mix(g[2], g[3]);
    Ur = axle_mix(u[0], u[1]);
    U = Ur > 1.0f ? 1.0f : Ur;
    /* Frozen while the AI's clock is at or below the deadline (sub_426D90 at 0x42711F and 0x42735E: the clock of the
       tick compared with +0x3E6C, at or below it skips the block). */
    frozen = g_clock <= b->slip_until;
    if (!frozen) {
        if (R < 0.9f && (V > 12.0f || b->slip_n > 0)) {
            float neutral = phys_neutral_throttle();
            if (F < 0.75f) {
                if (neutral < *thr) *thr = neutral;
            } else if (neutral < *thr) {
                *thr += (neutral - *thr) * (1.0f - R / 0.9f);
            }
        }
        /* Front-wheel drive: no throttle while the fronts slide and the rears hold. */
        if (PT->drive == 2 && 0.5f * (g[0] + g[1]) < 0.9f && V > 15.0f && 0.5f * (g[2] + g[3]) > 0.9f) *thr = 0;
        {
            float du = Ur - b->u_prev, P;
            if (du < 0) du = 0;
            P = 1.0f - du * V / AV->rp;
            if (P >= Ur) {
                if (V > 10.0f) {
                    *thr *= F * F;
                    if (*thr <= b->thr_cap) {
                        *thr *= F * F;
                        b->thr_cap = *thr;
                    }
                }
            } else if (Ur > b->u_prev) {
                float m = V / 60.0f > 1.0f ? 1.0f : V / 60.0f;
                *thr += 5.0f * m * (P - Ur);
                if (*thr < 0) *thr = 0;
                if (*thr <= b->thr_cap) {
                    *thr += 5.0f * m * (P - Ur);
                    if (*thr < 0) *thr = 0;
                    b->thr_cap = *thr;
                }
            }
        }
    }
    /* The use kept for the next tick's prediction is the blend before its cap (sub_426D90 at 0x4274FF; the capped one,
       written after it at +0x3E7C, is read by nothing before the next tick writes that field again). */
    b->u_prev = Ur;
    if (b->thr_cap < *thr) *thr = b->thr_cap;
    d = (1.0f - U) * AV->rt / (V > 1.0f ? V : 1.0f);
    if (d < 0.02f) d = 0.02f;
    if (d > 1.0f) d = 1.0f;
    b->thr_cap += d;
    if (b->thr_cap > 1.0f) b->thr_cap = 1.0f;
}

/* One pedal pass: it can only close the throttle and add brake. Bands: outer = max(available deceleration,
   0.1) x brake scale, inner = max(coasting deceleration, 0.05) x brake scale (the outer at least that),
   throttle = max(available acceleration, 0.1) x throttle scale. Full brake is the pedal where the tyres
   saturate. Between the inner band and zero the throttle eases from the holding throttle; front-wheel
   drive cars use 1 m/s bands. */
static void pedal_pass(float error, float a3, float a4, const Bot *b, float coast, float hold, float bmax, int fwd,
                       float *throttle, float *brake) {
    float t, k;
    if (fwd) {
        if (error < -1.0f) {
            t = 0;
            k = bmax;
        } else if (error <= 0) {
            t = 0;
            k = bmax * -error;
        } else if (error < 1.0f) {
            t = hold * error;
            k = 0;
        } else {
            float u = sim_fminf(error - 1.0f, 1.0f);
            t = u + (1.0f - u) * hold;
            k = 0;
        }
    } else {
        float outer = sim_fmaxf(b->b_dec, 0.1f) * a4, inner = sim_fmaxf(coast, 0.05f) * a4, band = sim_fmaxf(b->a_m, 0.1f) * a3;
        if (inner > outer) outer = inner;
        if (error < -outer) {
            t = 0;
            k = bmax;
        } else if (error < -inner) {
            t = 0;
            k = bmax * -(error + inner) / (outer - inner > 1.0e-4f ? outer - inner : 1.0e-4f);
        } else if (error < 0) {
            t = hold * (1.0f + error / inner);
            k = 0;
        } else if (error < band) {
            float u = error / band;
            t = u + (1.0f - u) * hold;
            k = 0;
        } else {
            t = 1.0f;
            k = 0;
        }
    }
    if (t > *throttle) t = *throttle;
    if (k < *brake) k = *brake;
    *throttle = t < 0 ? 0 : (t > 1.0f ? 1.0f : t);
    *brake = k < 0 ? 0 : (k > 1.0f ? 1.0f : k);
}

/* Newest sample weight w0, the one before w1, the oldest w2. */
static float blend3(float hist[3], int i, float now, float w0, float w1, float w2, float div) {
    hist[i] = now;
    return (hist[i] * w0 + hist[(i + 2) % 3] * w1 + hist[(i + 1) % 3] * w2) / div;
}

/* A waiting car's pedals (the game's controller states 0 to 4: sub_4318C0 calls sub_430FC0 in place of the driving
   blocks, then the tick's output smoothing as for a car driving): the tick's throttle and brake go through the (3, 2,
   1)/6 histories, the brake no lower than the tick's, and the histories' index moves on. A car waiting brake on thus
   leaves with the brake 0.5, then 0.17 (the real game's recordings 037 and 039 at the green, the player's car in its
   garage); until 23 November 2026 the port left the histories as they were while a car waited. */
static void wait_pedals(Bot *b, float *thr, float *brk) {
    int slot = b->hist_i;
    float t, k;
    if (slot < 0 || slot > 2) slot = 0;
    t = blend3(b->thr_hist, slot, *thr, 3.0f, 2.0f, 1.0f, 6.0f);
    k = blend3(b->brk_hist, slot, *brk, 3.0f, 2.0f, 1.0f, 6.0f);
    if (k < b->brk_hist[slot]) k = b->brk_hist[slot];
    b->hist_i = (slot + 1) % 3;
    *thr = t < 0 ? 0 : t > 1.0f ? 1.0f : t;
    *brk = k < 0 ? 0 : k > 1.0f ? 1.0f : k;
}

/* Impulses another car owes: summed until the receiving car steps. */
/* The multiplayer's share of a contact to a remote car (ai_set_remote_kick), and the car whose pass gave the impulses
   being routed (-1 the player's car, -2 the safety car, else the AI index). */
static AiRemoteKickFn g_remote_kick_fn;
static int g_react_by = -1;

static void push_impulse(int index, const float imp[3], const float pt[3], const float move[3]);

void ai_push_impulse(int index, const float imp[3], const float pt[3]) {
    push_impulse(index, imp, pt, 0);
}

/* move: a remote car's share of the contact's depth (world m), else 0. */
static void push_impulse(int index, const float imp[3], const float pt[3], const float move[3]) {
    Bot *b;
    int k;
    if (index < 0 || (index >= g_count && !(index == PL_ID && g_pl_ai))) return;
    b = &g_bot[index];
    if (index < g_count && b->remote) {
        /* A remote car (spec_contact 8 point 4): its change of velocity from the impulse, Dv = J / m and
           Dw = I^-1 (r x J) on its principal moments, to the network's prediction of it (which keeps 75 %). */
        PhysRival r;
        float dv[3], dw[3], cg[3], arm[3], t[3], tl[3];
        if (!g_remote_kick_fn || !b->car) return;
        memset(&r, 0, sizeof(r));
        phys_state_rival(b->car, &r);
        if (!(r.mass > 1.0f)) return;
        for (k = 0; k < 3; k++) {
            dv[k] = imp[k] / r.mass;
            cg[k] = r.pos[k] + r.rot[k] * r.cg[0] + r.rot[3 + k] * r.cg[1] + r.rot[6 + k] * r.cg[2];
            arm[k] = pt[k] - cg[k];
        }
        t[0] = arm[1] * imp[2] - arm[2] * imp[1];
        t[1] = arm[2] * imp[0] - arm[0] * imp[2];
        t[2] = arm[0] * imp[1] - arm[1] * imp[0];
        for (k = 0; k < 3; k++) {
            float in = r.inertia[k] > 1.0e-3f ? r.inertia[k] : 1.0e-3f;
            tl[k] = (r.rot[3 * k] * t[0] + r.rot[3 * k + 1] * t[1] + r.rot[3 * k + 2] * t[2]) / in;
        }
        for (k = 0; k < 3; k++) dw[k] = r.rot[k] * tl[0] + r.rot[3 + k] * tl[1] + r.rot[6 + k] * tl[2];
        g_remote_kick_fn(index, g_react_by, dv, dw, move);
        return;
    }
    for (k = 0; k < 3; k++) {
        b->pend_imp[k] = b->pend_on ? b->pend_imp[k] + imp[k] : imp[k];
        b->pend_pt[k] = pt[k];
    }
    b->pend_on = 1;
}

static void route_reactions(void) {
    PhysReaction r[g_count + 2];
    int n = phys_take_reactions(r, g_count + 2), i, k;
    for (i = 0; i < n; i++) {
        if (r[i].id < 0) {
            for (k = 0; k < 3; k++) {
                g_player_imp[k] = g_player_pend ? g_player_imp[k] + r[i].impulse[k] : r[i].impulse[k];
                g_player_pt[k] = r[i].point[k];
            }
            g_player_pend = 1;
        } else {
            push_impulse(r[i].id, r[i].impulse, r[i].point, r[i].move);
        }
    }
}

/* The ticks on which an AI car meets the other AI cars (spec_contact 1.2, spec_annexes_physique 9.3): every
   round(40 / R) ticks of 1/40 s, R = AI to AI Collision Rate of the PLR (default 20, 1 to 40; the FPU's rounding, a
   half to even): 20 Hz by default. The player is met at every tick. */
static int g_aiai_due = 1;
/* The player's car is in the game's collision set: it steps and the general pass runs at its 9th steps
   (ai_general_pass); its state is g_hold during the tick. PL_HUMAN names it as the car of a pass. */
static int g_coll_player;
#define PL_HUMAN (-1)

/* One rival of a pass from a car's state as the general pass has it (spec_contact 16): its pose, velocities, mass,
   hull and wheels; the state it gets its share in at once. */
static int grid_key_of(int id) {
    return id == -1 || id == PL_ID ? AI_GRID_PLAYER : id == -2 || id == SC_I ? AI_GRID_SC : AI_GRID_FIELD + id;
}

static void rival_of(PhysRival *r, void *state, int id, int fixed) {
    memset(r, 0, sizeof(*r));
    phys_state_rival(state, r);
    r->id = id;
    r->grid = grid_key_of(id);
    r->fixed = fixed;
    r->field = !fixed;
    r->state = state;
}

/* A car where it stands for the objects' advance (objects_car_place): its CG and its grid radius, R_max + 0.1 m. */
static void grid_place(int key, const void *state) {
    PhysRival r;
    float cg[3];
    int k;
    memset(&r, 0, sizeof(r));
    phys_state_rival(state, &r);
    for (k = 0; k < 3; k++) cg[k] = r.pos[k] + r.rot[k] * r.cg[0] + r.rot[3 + k] * r.cg[1] + r.rot[6 + k] * r.cg[2];
    objects_car_place(key, cg, r.rmax + 0.1f);
}

/* The cars the pass of car self meets (spec_contact 1.2, 1.3, 16.3): every car in the session but itself; between two
   AI cars (the safety car and the player's car under the AI are AI cars) only on the ticks of AI to AI Collision Rate;
   the safety car only with Safety Car Collidable. */
static void set_traffic(int self) {
    PhysRival r[g_count + 3];
    int n = 0, j, self_ai = self != PL_HUMAN, aiai = !self_ai || g_aiai_due;
    if (g_coll_player && self != PL_HUMAN && g_hold) rival_of(&r[n++], g_hold, -1, 0);
    if (g_pl_ai && self != PL_ID && aiai && g_bot[PL_ID].state != ST_GARAGE && g_bot[PL_ID].car) {
        /* The player's car driven by the AI: met as an AI car, at the AI to AI collision rate (spec_controle_ia 4.1). */
        Bot *o = &g_bot[PL_ID];
        rival_of(&r[n++], o->cur ? o->cur : o->car, PL_ID, 0);
    }
    if (!aiai) {
        /* A pair is filtered by the rate only when both cars are the AI's (controller type 1, spec_contact 1.2, 16.3): a
           remote car (type 2, the multiplayer's) is met at every pass, as the player's car. None off line. */
        for (j = 0; j < g_count && n < g_count + 3; j++) {
            Bot *o = &g_bot[j];
            if (j == self || !o->remote || !o->car || o->state == ST_GARAGE || o->rm_hidden || !o->rm_collide) continue;
            rival_of(&r[n++], o->car, j, 0);
            r[n - 1].state = 0;
            r[n - 1].fade_cut = ai_rival_fade_cut(j);
        }
        phys_set_rivals(r, n);
        return;
    }
    if (self != SC_I && g_lead.shown && sc_bot()->car && settings_value("Safety Car Collidable", 1.0f) >= 1.0f) {
        Bot *o = sc_bot();
        rival_of(&r[n++], o->cur ? o->cur : o->car, -2, 1);
    }
    for (j = 0; j < g_count; j++) {
        Bot *o;
        if (j == self || n >= g_count + 3) continue;
        o = &g_bot[j];
        if (o->state == ST_GARAGE || !o->car) continue;
        if (o->remote && (o->rm_hidden || !o->rm_collide)) continue;
        rival_of(&r[n++], o->cur ? o->cur : o->car, j, 0);
        if (o->remote) {
            /* A remote car (multiplayer, spec_contact 6.2, 8): the impulse fades with its state's age, its share goes to
               the network's prediction of it (owed, then ai_push_impulse), never to its state here. */
            r[n - 1].state = 0;
            r[n - 1].fade_cut = ai_rival_fade_cut(j);
        }
    }
    phys_set_rivals(r, n);
}

/* An AI car touched by a car (spec_contact 16.9, sub_4243C0 as a landmark): damaged (mechanical state not 0), its pit
   decision comes 5 s from now, without waiting for the line; then the game's two draws of its chat message (the
   message itself goes to the chat only, a multiplayer thing): rand() % (c + 5), and when 0 rand() % N; c, the dialog's
   count, stays 0 off line. */
static void ai_contact(int id, float z_local, int mech) {
    Bot *b = id == SC_I || id == -2 ? sc_bot() : id >= 0 && (id < g_count || id == PL_ID) ? &g_bot[id] : 0;
    (void)z_local;
    if (!b) return;
    if (mech != 0) b->line_check = g_clock + 5.0f;
    if (game_rand() % 5 == 0) (void)(game_rand() % (g_count + 1));
}

/* The car's waypoint for its collision pass's track filter (spec_annexes_physique 9.2): wp_pos (the line point less the
   perpendicular times the dry line), the unit perpendicular, and the smallest wp_dwidth collision widths of it and its
   two neighbours. No AIW widths: the track is always tested. */
static void ai_track_ctx(const Bot *b, PhysAiTrack *t) {
    TrackPoint p, q;
    float len;
    int s;
    memset(t, 0, sizeof(*t));
    if (!g_aw_ok || b->wp < 0 || b->wp >= g_aw_n || !wp_line(b->wp, &p)) return;
    len = sqrtf(p.px * p.px + p.py * p.py + p.pz * p.pz);
    if (!(len > 1.0e-6f)) return;
    t->wp[0] = p.x - p.px * p.dry;
    t->wp[1] = p.y - p.py * p.dry;
    t->wp[2] = p.z - p.pz * p.dry;
    t->perp[0] = p.px / len;
    t->perp[1] = p.py / len;
    t->perp[2] = p.pz / len;
    t->coll_l = g_aw_dl[b->wp];
    t->coll_r = g_aw_dr[b->wp];
    for (s = 0; s < 2; s++) {
        int w = s ? p.next : p.prev;
        float *at = s ? t->next : t->prev;
        if (w < 0 || w >= g_aw_n || !wp_line(w, &q)) continue;
        at[0] = q.x - q.px * q.dry;
        at[1] = q.y - q.py * q.dry;
        at[2] = q.z - q.pz * q.dry;
        if (s) t->has_next = 1;
        else t->has_prev = 1;
        t->coll_l = sim_fminf(t->coll_l, g_aw_dl[w]);
        t->coll_r = sim_fminf(t->coll_r, g_aw_dr[w]);
    }
    t->on = 1;
}

/* ---------- Traffic on a one-line AIW: neighbours, gap keeping, passing by lateral bounds ---------- */

static float track_heading(const TrackPoint *p);

/* Free distance ahead of every waypoint on each side (0 low / width_l, 1 high / width_r) at whole
   lateral steps k = 1..7 m: the road ahead until the first waypoint whose half-width on that side
   is k or less, at most 500 m. k = 0 is always 500. */
static void free_point(int i);

static void build_free(void) {
    int n = track_line_count(), i;
    free(g_free);
    g_free = 0;
    g_free_n = 0;
    if (n <= 0) return;
    g_free = xmalloc(sizeof(float) * (size_t)n * 16);
    g_free_n = n;
    for (i = 0; i < n; i++) free_point(i);
}

/* Entry k (1..7 m) of waypoint i: the distance, from this waypoint's segment on, to the first following waypoint whose
   half-width on that side (from the line, less 1.5 m) is at most k. At most 500. */
static void free_point(int i) {
    int side, k;
    if (!g_free || i < 0 || i >= g_free_n) return;
    {
        for (side = 0; side < 2; side++) {
            for (k = 0; k < 8; k++) {
                float run = 0;
                int cur, steps = 0;
                TrackPoint p, q;
                if (k == 0 || !wp_line(i, &p) || p.next < 0) {
                    g_free[(i * 2 + side) * 8 + k] = 500.0f;
                    continue;
                }
                if (wp_line(p.next, &q)) run = sqrtf((q.x - p.x) * (q.x - p.x) + (q.z - p.z) * (q.z - p.z));
                cur = p.next;
                while (run < 500.0f && steps < 400 && wp_line(cur, &p)) {
                    float wl = p.width_l > 0.5f ? p.width_l : 50.0f, wr = p.width_r > 0.5f ? p.width_r : 50.0f;
                    float half = side ? wr - 1.5f - p.dry : wl - 1.5f + p.dry;
                    if (half <= (float)k) break;
                    if (p.next < 0 || p.next == cur || !wp_line(p.next, &q)) break;
                    run += sqrtf((q.x - p.x) * (q.x - p.x) + (q.z - p.z) * (q.z - p.z));
                    cur = p.next;
                    steps++;
                }
                g_free[(i * 2 + side) * 8 + k] = run < 500.0f ? run : 500.0f;
            }
        }
    }
}

/* Free road for a target line latitude, read on my waypoint: k = the latitude truncated toward 0; 500 at 0,
   else the high table for k > 0 and the low one for k < 0. */
static float free_ahead(int wp, float lat_line) {
    int k = (int)lat_line, side = k > 0;
    if (k == 0) return 500.0f;
    if (k < 0) k = -k;
    if (k > 7) k = 7;
    if (wp < 0 || wp >= g_free_n || !g_free) return 500.0f;
    return g_free[(wp * 2 + side) * 8 + k];
}

static float g_cap_floor = 5.0f;

/* CrashRecovery (PLR QUICK / MULTI CrashRecovery, default 3; sub_5A6E50 as a landmark; spec_replacements 2), every
   0.125 s for each car on the move, the loaded one. Bit 2: a car upside down (up axis under 0.5) and under 5 m/s for
   more than 4 s is stopped and set back on its wheels where it is (heading kept, turned about its placement point).
   Bit 1: the pose (origin and the game's angles) is recorded each metre while every wheel has a ground triangle under
   it (at least three on the car, under 45 degrees of lean, over 1 m/s, no failed check); two or more wheels without a
   triangle for more than 24 checks (3 s), or all of them two checks running (a car beyond the map's edge or under it),
   send the car back to that pose, stopped, exactly there. A wheel off the ground keeps its triangle: before 15
   November a wheel more than 0.25 m clear of its surface counted, and a car lifted in a crash or lying on another went
   back to its pose, often again at every check (Jacksonville500, 40 cars: 19 681 moves in 11 minutes). The placement
   no longer prepares the car again (tyres, brakes, failure timers): phys_recover. */
static void crash_recovery(Bot *b) {
    float uy = b->rot[4], v = b->speed;
    int r, s;
    if (g_crash & 2) {
        if (uy >= 0.5f || v >= 5.0f) {
            b->flip_t = 0;
        } else {
            b->flip_t += 0.125f;
            if (b->flip_t > 4.0f) {
                float from[3];
                char why[64];
                memcpy(from, b->pos, sizeof(from));
                snprintf(why, sizeof(why), "up %.2f v %.1f", uy, v);
                b->flip_t = 0;
                phys_recover_upright(b->front_z);
                pull_car(b);
                ai_reloc_note(bot_who(b), "crash-flip", from, b->pos, why);
            }
        }
    }
    if (g_crash & 1) {
        phys_wheel_surface(&r, &s);
        if (!b->safe_ok || (s == 0 && r >= 3 && uy > 0.7071f && v > 1.0f && b->fail_n == 0)) {
            float dx = b->pos[0] - b->safe_pos[0], dy = b->pos[1] - b->safe_pos[1], dz = b->pos[2] - b->safe_pos[2];
            if (!b->safe_ok || dx * dx + dy * dy + dz * dz > 1.0f) {
                memcpy(b->safe_pos, b->pos, sizeof(b->safe_pos));
                phys_pose_angles(b->safe_ang);
                b->safe_ok = 1;
            }
        } else if ((s == r && b->fail_n > 0) || b->fail_n > 24) {
            float from[3];
            char why[96];
            memcpy(from, b->pos, sizeof(from));
            snprintf(why, sizeof(why), "wheels %d without ground %d checks %d up %.2f v %.1f", r, s, b->fail_n, uy, v);
            phys_recover(b->safe_pos, b->safe_ang);
            pull_car(b);
            ai_reloc_note(bot_who(b), "crash-track", from, b->pos, why);
        }
        b->fail_n = s <= 1 ? 0 : (b->fail_n < 255 ? b->fail_n + 1 : 255);
    }
}

/* Vehicle Removal's place (sub_5A0DA0 as a landmark, spec_replacements 3): a car stationary near the track, measured at
   the waypoint nearest its CG (all branches, by wp_pos): within 7 m beyond the road's edge on its side, or on a side
   whose collision width (wp_dwidth) is not wider than the road (a wall at the edge). */
int ai_removal_near_track(const float cg[3]) {
    int i, n = track_line_count(), best = -1;
    float bd = 1.0e30f, lat, wx, wy, wz, out;
    TrackPoint p;
    for (i = 0; i < n; i++) {
        float dx, dy, dz, d;
        if (!wp_line(i, &p)) continue;
        dx = cg[0] - (p.x - p.px * p.dry);
        dy = cg[1] - (p.y - p.py * p.dry);
        dz = cg[2] - (p.z - p.pz * p.dry);
        d = dx * dx + dy * dy + dz * dz;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    if (best < 0 || !wp_line(best, &p)) return 1;
    wx = p.x - p.px * p.dry;
    wy = p.y - p.py * p.dry;
    wz = p.z - p.pz * p.dry;
    lat = (cg[0] - wx) * p.px + (cg[1] - wy) * p.py + (cg[2] - wz) * p.pz;
    if (lat >= 0) {
        out = lat - p.width_r;
        if (g_aw_ok && best < g_aw_n && !(g_aw_dr[best] > p.width_r)) return 1;
    } else {
        out = -lat - p.width_l;
        if (g_aw_ok && best < g_aw_n && !(g_aw_dl[best] > p.width_l)) return 1;
    }
    return out < 7.0f;
}

/* Vehicle Removal (PLR "Vehicle Removal", 30 s; sub_5A0DA0 as a landmark; spec_replacements 3) for an AI car on the
   move (not the safety car parked at its place, nor a car at its stall or in its garage: parked cars are not run), at
   each CrashRecovery check, whatever its bits, under 2 m/s.
   - A car in the race (finish status 0), retiring or not: from a point it left by more than 1 + 0.08 VR m on its wheels
     (up axis 0.5 or more), the time it stays there after the green, out of its pit service, not within 2 m of its
     garage. Past VR seconds its engine smoke goes out and, in a race, its retirement is recorded: this is where an AI
     car's finish status becomes 2 (sub_467C70, the retirement event with the car's reason, read by sub_467BF0) - a
     car that left the road with a broken engine stands there, still in the race for the monitor, until then. Near the
     track (ai_removal_near_track) it is out (mechanical state 2) and, in a race, put in its garage, stopped, with no
     setting on the ground; farther off, the game's AI parks it at its next tick (retired and under 1 m/s): the port
     parks it at once too.
   - A car that finished (status 1; the port has no disqualified AI): standing within 2.2 m of a point for 15 s, its
     engine smoke goes out and, in a race, its driver leaves the car (driver_out: the port draws no driver apart, the
     flag is kept for the drawing). */
static void bot_removal(Bot *b, int release) {
    float vr = g_removal, t = b->rm_t, cg[3], d[3], r2, home[3];
    int k, near;
    b->rm_t = 0;
    if (b->speed * b->speed > 4.0f || b->retired == 2 || b->state == ST_GARAGE || b->state == ST_STOP) return;
    phys_cg_world(cg);
    for (k = 0; k < 3; k++) d[k] = cg[k] - b->rm_ref[k];
    if (b->finished) {
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 2.2f * 2.2f) {
            memcpy(b->rm_ref, cg, sizeof(cg));
            return;
        }
        b->rm_t = t + 0.125f;
        if (b->rm_t > 15.0f) {
            b->rm_t = 0;
            phys_ai_effects_off();
            if (g_race.race) b->driver_out = 1;
        }
        return;
    }
    r2 = (1.0f + 0.08f * vr) * (1.0f + 0.08f * vr);
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > r2 && b->rot[4] >= 0.5f) {
        memcpy(b->rm_ref, cg, sizeof(cg));
        return;
    }
    if (!release) return;
    phys_ref_point(b->front_z, home);
    for (k = 0; k < 3; k++) d[k] = home[k] - b->home[k];
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 4.0f) return;
    b->rm_t = t + 0.125f;
    if (!(b->rm_t > vr)) return;
    near = ai_removal_near_track(cg);
    if (near) phys_vehicle_removed();
    else phys_ai_effects_off();
    b->mech = phys_ai_mech(&b->dmg_x);
    if (!g_race.race) return;
    {
        float ang[3] = {0, b->home_yaw, 0}, o[3], from[3];
        memcpy(from, b->pos, sizeof(from));
        phys_origin_for(b->front_z, b->home, ang, o);
        phys_recover(o, ang);
        pull_car(b);
        b->state = ST_GARAGE;
        b->speed = 0;
        b->to_box = b->want_pit = b->leaving = 0;
        b->retired = 2;
        b->done = 1;
        /* The reason the monitor shows: the car's own first failure, else a wheel torn off, else the dry tank (retire_check
           noted it for a car that was retiring); none: "DNF". */
        if (!b->dnf_why) b->dnf_why = phys_dnf_reason() ? phys_dnf_reason() : b->wheels_off > 0 ? 6 : b->fuel <= 0.001f ? 9 : 0;
        b->rec = REC_NONE;
        b->rm_t = 0;
        ai_reloc_note(bot_who(b), "removal", from, b->pos, near ? "Vehicle Removal: in its garage" : "Vehicle Removal: retired far from the track, in its garage");
    }
}

static void lower_cap(float *cap, float x) {
    if (x < g_cap_floor) x = g_cap_floor;
    if (x < *cap) *cap = x;
}

static int lower_hi(Bot *b, float x) {
    if (!(x < b->hi_b)) return 0;
    b->hi_b = x > b->lo_b ? x : b->lo_b;
    return 1;
}

static int raise_lo(Bot *b, float x) {
    if (!(x > b->lo_b)) return 0;
    b->lo_b = x < b->hi_b ? x : b->hi_b;
    return 1;
}

/* Curvature of the waypoint centres around index (1/m). */
static float wp_curv(int index) {
    TrackPoint a, m, c;
    float d1x, d1z, d2x, d2z, l1, l2;
    if (!wp_line(index, &m) || m.prev < 0 || m.next < 0 || !wp_line(m.prev, &a) || !wp_line(m.next, &c)) return 0;
    d1x = m.x - a.x; d1z = m.z - a.z;
    d2x = c.x - m.x; d2z = c.z - m.z;
    l1 = sqrtf(d1x * d1x + d1z * d1z);
    l2 = sqrtf(d2x * d2x + d2z * d2z);
    if (l1 < 0.01f || l2 < 0.01f) return 0;
    return sqrtf((d2x / l2 - d1x / l1) * (d2x / l2 - d1x / l1) + (d2z / l2 - d1z / l1) * (d2z / l2 - d1z / l1)) / (0.5f * (l1 + l2));
}

typedef struct Near {
    int who;         /* AI index, or -1 for the player */
    int slot;        /* its slot, 0 .. 4 (sub_422720: by distance) */
    float pos[3], vel[3];
    float dist2, d, y;
    float d_prev;    /* the d its slot held from its last measure (the 7 m rule, sub_430A90) */
    int wp;
    TrackPoint p;
    float lat, lat_dot, v_o, dvh, acc;
    float pace;
} Near;

/* Waypoint of another car (sub_4246B0): the nearest centre, by the 3D distance, among my current waypoint and the next 19
   of my way, none from 109.5 m on; that one only if the car is inside its road + 2.5 m on its side, else none. A car just
   behind me so gets my current waypoint. Until 23 November 2026 the port took the nearest of those with the car inside
   their road (and my current one for a car behind me without any): a car beside the road at the nearest point was given
   a farther one. */
static int other_wp(const Bot *b, const float pos[3], float d, TrackPoint *out) {
    TrackPoint p, q;
    int cur = b->wp, best = -1, i;
    float best_d2 = 12000.0f, lat, wl, wr;
    (void)d;
    for (i = 0; i < 20 && cur >= 0 && wp_line(cur, &p); i++) {
        float dx = pos[0] - p.x, dy = pos[1] - p.y, dz = pos[2] - p.z, d2 = dx * dx + dy * dy + dz * dz;
        int nx;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = cur;
            q = p;
        }
        nx = follow_next(b, &p, cur);
        if (nx < 0) break;
        cur = nx;
    }
    if (best < 0) return -1;
    lat = point_lat(&q, pos);
    wl = q.width_l > 0.5f ? q.width_l : 50.0f;
    wr = q.width_r > 0.5f ? q.width_r : 50.0f;
    if ((lat > 0 && wr + 2.5f < lat) || (lat < 0 && -lat > wl + 2.5f)) return -1;
    *out = q;
    return best;
}

/* Gap keeping behind car o (one-line follow, or a partner): margin m, lateral weight wl, onto the
   ceiling cap. dv is the closing speed in use. The safety distance divides by the deceleration of the
   braking walk's first segment (the friction ellipse, so short on a straight and long in a corner). Not too
   close yet: when the gap would close at the other's present acceleration, the time it takes is walked on my
   expected speeds; where it ends (before my braking walk runs out) the ceiling is v_o - 1 + (v - R). The other's own
   length (sub_4251F0: its 0x3ECC; until 23 November 2026 the port took mine). Held up long enough with room in the
   planner, an opportunity to pass opens for 1 s, unless another car is ahead nearer than this one + 10 m: each other
   slot's last d (sub_4251F0 after the opportunity: the five slots' 0x3F3C, whatever each holds now; spec_peloton2 6.3). */
static const AiVeh *near_veh(const Near *o);
static void keep_gap(Bot *b, Opp *r, const Near *o, int queue_o, float dv, float m, float wl, float *cap, float clock, float dt) {
    AiVeh *const AV = veh_sel(b);
    float a = b->aggr, v = b->speed, n, f, beta, mu, vstar = 0, ab = b->b_dec, Lo = near_veh(o)->len;
    int have = 0;
    n = (float)(queue_o + 1);
    if (-0.75f * o->acc > n) n = -0.75f * o->acc;
    f = (v > 1.0f && v > o->d) ? n * (1.0f - o->d / v) : 1.0f;
    beta = 25.0f * (1.35f - a) * (-dv) / ab;
    mu = dv < 0 ? f * beta : beta - f;
    if (dv <= 0) {
        float e = o->d - (Lo + mu + m);
        if (e < 0) {
            vstar = v + e;
            have = 1;
            r->tight = (r->tight > clock ? r->tight : clock) + 5.0f * dt;
        } else if (o->acc != 0) {
            float B = v - o->v_o, disc = B * B - 4.0f * o->acc * e;
            if (disc >= 0) {
                float tau = (sqrtf(disc) - B) / (-2.0f * o->acc), tr, uprev = v, R;
                TrackPoint p;
                int cur = b->wp, steps = 0;
                R = (AV->walk_v && cur >= 0 && cur < g_geo_n) ? AV->walk_v[cur] : v;
                tr = tau - ((cur >= 0 && cur < g_geo_n && g_len3) ? g_len3[cur] : 5.0f) / (v > 0.1f ? v : 0.1f);
                while (tr > 0 && steps++ < 200 && cur >= 0 && wp_line(cur, &p)) {
                    int nx = follow_next(b, &p, cur);
                    float u, len;
                    if (nx < 0 || nx >= g_geo_n) break;
                    cur = nx;
                    R = AV->walk_v ? AV->walk_v[cur] : v;
                    if (R <= 0.9f * AV->vmin) break;
                    /* The expected speed drops to R + H where that is under my speed; elsewhere it keeps the last one
                       (sub_4251F0: the running margin H - v + R, the speed taken only while it is negative), not my
                       speed again. */
                    u = R + b->margin_h < v ? R + b->margin_h : uprev;
                    if (u < 0.1f) u = 0.1f;
                    len = g_len3 ? g_len3[cur] : 5.0f;
                    tr -= len / (0.5f * (uprev + u));
                    uprev = u;
                }
                /* Where the walk stopped, the point's speed above 0.9 Vmin, the current waypoint's too when the gap
                   closes before it (sub_4251F0; until 23 November 2026 the port did not test that one). */
                if (R > 0.9f * AV->vmin) {
                    vstar = o->v_o - 1.0f + (v - R);
                    have = 1;
                }
            }
        }
        if (have) {
            if (vstar < v) {
                r->tight = (r->tight > clock ? r->tight : clock) + 5.0f * dt;
                if (b->queue < queue_o + 1) b->queue = queue_o + 1;
            }
            /* The lateral term max(0, |y| - 1.25) x 0.33333334 (the game's float third), none under a pending caution with
               the order frozen for a car above 10 m/s, whoever calls; one expression, as the game keeps it in its
               registers up to the call (sub_4251F0). */
            if (g_yel.state == 1 && g_yel.freeze && o->v_o > 10.0f) lower_cap(cap, vstar);
            else lower_cap(cap, vstar + 5.0f * ((fabsf(o->y) - 1.25f > 0 ? fabsf(o->y) - 1.25f : 0) * 0.33333334f * wl));
            if (v + a > vstar) {
                if (clock <= r->adv_cont) {
                    r->adv += 0.01f * ab;
                    if (r->adv > b->margin_h) r->adv = b->margin_h;
                } else {
                    r->adv_t0 = clock;
                    r->adv = 0.2f * ab;
                }
                r->adv_cont = clock + 0.5f;
                if (b->margin_h > 15.0f && r->adv > 3.0f && clock - r->adv_t0 > 2.0f) {
                    int k;
                    r->chance = clock + 1.0f;
                    for (k = 0; k < 5; k++)
                        if (k != o->slot && 0 < b->sl_d[k] && o->d + 10.0f > b->sl_d[k]) r->chance = -1.0f;
                }
                if (r->adv > r->adv_max) r->adv_max = r->adv;
            }
        }
    } else {
        float ov = Lo + m - o->d;
        if (ov > 0) lower_cap(cap, v + dv - ov + 6.667f * wl * (fabsf(o->y) - 1.0f > 0 ? fabsf(o->y) - 1.0f : 0));
    }
}

/* Every 5 s: the remembered advantage over each opponent fades (sub_42B5B0). */
static void fade_advantage(Bot *b) {
    int j;
    for (j = 0; j <= PL_ID; j++) {
        Opp *r = &b->opp[j];
        if (r->adv_max >= 8.0f) r->adv_max *= 0.9f;
        else if (r->adv_max >= 4.0f) r->adv_max -= 0.2f;
        else r->adv_max -= 0.1f;
    }
}

/* The opponent records as every placement leaves them (sub_4304B0, the loop at 0x4308A9): no decision and its time 0,
   no opportunity, no advantage stored (the advantage and its maximum 0), the held-up stretch ended (-1), t_tight 0, not
   alongside; the advantage's fade due at the car's first driving tick (0x56F4 = -1). */
static void opp_place_reset(Bot *b) {
    int j;
    b->adv_next = -1.0f;
    b->partner = 0;
    if (!b->opp) return;
    for (j = 0; j <= PL_ID; j++) {
        Opp *r = &b->opp[j];
        r->act = 0;
        r->act_until = 0;
        r->beside = 0;
        r->tight = 0;
        r->adv = 0;
        r->adv_max = 0;
        r->adv_cont = -1.0f;
        r->chance = 0;
    }
}

/* The human player in the lane's register (sub_425CC0 -> sub_55DA60: a car whose waypoint steps from the main loop onto
   the pit branch 1 is registered, and leaves it back on branch 0; the human's waypoint step runs as every car's): his
   place while he drives with the waypoint the running order gives him (order_step, his nearest) on branch 1; 0 else. */
static const float *pl_register(const float *drive_pos) {
    TrackPoint p;
    if (!drive_pos || g_pl_ai || g_no_player || g_bot[PL_ID].ro_wp < 0 || !wp_line(g_bot[PL_ID].ro_wp, &p) || p.branch != 1) return 0;
    return drive_pos;
}

/* The human player at his garage's spot or his stall: his point R within sqrt 3 m of either (sub_4245B0, sub_424630 on
   his car, as for every car of the pack; a car without a pit takes the pit 0's), so that the pack keeps his slot without
   measuring him. */
static int pl_parked_now(void) {
    float at[3], yaw;
    int pit = g_pl_pit >= 0 ? g_pl_pit : 0, k, near = 0;
    for (k = 0; k < 2 && !near; k++) {
        float d2 = 0;
        int j;
        if (!(k == 0 ? track_garage(pit, g_pl_pit >= 0 && g_pl_spot >= 0 ? g_pl_spot : 0, at, &yaw) : track_pit(pit, at, &yaw))) continue;
        for (j = 0; j < 3; j++) d2 += (g_pl_ref[j] - at[j]) * (g_pl_ref[j] - at[j]);
        near = d2 < 3.0f;
    }
    return near;
}

/* The game's running order of the cars (sub_420FA0, sub_420F70; the ring sub_422720 walks; manual, "AI: the neighbour
   slots, the overtaking candidate and the opportunity's cancellation"): a ring of the session's cars, made in the
   vehicles' order (the player's car, slot 0, then the field by slot) when the cars change, each car with its place on
   the lap (0x5974, the waypoint step's: its current waypoint's lap distance, the one of the main loop's point it links to
   while it is on the pit branch). With 6 cars or more, once a step after every car's waypoint step, each car from the
   one after the head on goes back past every car before it whose place is lower (the head, the farthest on the lap,
   included: it then becomes the head); with fewer the ring keeps the vehicles' order. ro_next goes toward the cars
   behind on the lap, ro_prev toward those ahead. The order holds the human player's car too: a car without a waypoint
   of its own (in its garage, or the human player's, whose waypoint step the port does not run) is placed at the
   waypoint nearest to its place (sub_41AEE0). */
static int ro_member(int id) {
    if (id == PL_ID) return !g_no_player;
    return id >= 0 && id < g_count && !g_bot[id].booted;
}

/* The human player's place when he does not drive: his garage's spot (the AIW's, sub_482E80 as a landmark). */
static int pl_parked_place(float out[3]) {
    float yaw;
    if (g_pl_pit >= 0 && track_garage(g_pl_pit, g_pl_spot >= 0 ? g_pl_spot : 0, out, &yaw)) return 1;
    return track_garage(0, 0, out, &yaw);
}

/* A car's place as the others read it (the 40 Hz object's position): an AI car's CG, the human player's place while he
   drives (g_pl_tx), else his garage's spot. 0 when none is known. */
static int ro_place(int id, const float *player, float out[3]) {
    if (id == PL_ID && !g_pl_ai) {
        if (player) memcpy(out, player, 3 * sizeof(float));
        else if (g_pl_timed) memcpy(out, g_pl_tx, 3 * sizeof(float));
        else return pl_parked_place(out);
        return 1;
    }
    if (id < 0 || id > PL_ID) return 0;
    memcpy(out, g_bot[id].car ? g_bot[id].cgw : g_bot[id].pos, 3 * sizeof(float));
    return 1;
}

/* The place on the lap of a waypoint (0x5974): its lap distance, the main loop's point it links to on the pit branch. */
static float ro_wp_s(int w) {
    TrackPoint p, q;
    if (w < 0 || !wp_line(w, &p)) return 0;
    if (p.branch == 1 && p.link >= 0 && wp_line(p.link, &q) && q.branch == 0) return q.along;
    return p.along;
}

/* Every car's place on the lap, then the ring made again if the cars changed and its step of sorting (sub_420FA0), after
   every car's waypoint step (step_marks) and before the controllers. The safety car is not in the ring; its place is
   kept for its own walk from the car nearest to it on the lap (sub_420E90). */
static void order_step(const float *player) {
    int ids[g_count + 1], n = 0, i, j;
    if (!g_no_player) ids[n++] = PL_ID;
    for (i = 0; i < g_count; i++) {
        if (g_bot[i].booted) continue;
        /* By vehicle slot (the field is kept in slot order; this keeps it so if it were not). */
        for (j = n; j > (g_no_player ? 0 : 1) && g_bot[ids[j - 1]].slot > g_bot[i].slot; j--) ids[j] = ids[j - 1];
        ids[j] = i;
        n++;
    }
    for (i = -1; i < n; i++) {
        Bot *q = i < 0 ? sc_bot() : &g_bot[ids[i]];
        float at[3];
        if (i < 0 && (!g_lead.shown || !q->car)) continue;
        if (i >= 0 && ids[i] == PL_ID && !g_pl_ai) {
            if (!ro_place(PL_ID, player, at)) continue;
            q->ro_wp = track_nearest_wp(at, q->ro_wp, 0);
            q->ro_s = ro_wp_s(q->ro_wp);
        } else if (q->wp >= 0) {
            q->ro_s = ro_wp_s(q->wp);
        } else {
            q->ro_wp = track_nearest_wp(q->car ? q->cgw : q->pos, q->ro_wp, 0);
            q->ro_s = ro_wp_s(q->ro_wp);
        }
    }
    if (n != g_ro_n) g_ro_head = -1;
    if (n == 0) return;
    if (g_ro_head < 0) {
        for (i = 0; i < n; i++) {
            g_bot[ids[i]].ro_next = ids[(i + 1) % n];
            g_bot[ids[i]].ro_prev = ids[(i + n - 1) % n];
        }
        g_ro_head = ids[0];
        g_ro_n = n;
    }
    if (n >= 6) {
        int v1 = g_ro_head, v2 = -1, nx = g_bot[g_ro_head].ro_next, stop;
        do {
            if (v2 >= 0) {
                while (g_bot[g_bot[v1].ro_prev].ro_s < g_bot[v1].ro_s) {
                    int pp = g_bot[v2].ro_prev, nn = g_bot[v1].ro_next;
                    g_bot[pp].ro_next = v1;
                    g_bot[nn].ro_prev = v2;
                    g_bot[v2].ro_next = nn;
                    g_bot[v1].ro_prev = pp;
                    g_bot[v1].ro_next = v2;
                    g_bot[v2].ro_prev = v1;
                    if (v2 == g_ro_head) {
                        g_ro_head = v1;
                        break;
                    }
                    v2 = g_bot[v1].ro_prev;
                }
            }
            v1 = nx;
            stop = g_ro_head == nx;
            nx = g_bot[nx].ro_next;
            v2 = g_bot[v1].ro_prev;
        } while (!stop);
    }
}

/* A car at its garage's spot or its stall: its point R within sqrt 3 m of either (sub_4245B0, sub_424630). Its slot is
   kept but not measured. */
static int ro_parked(const Bot *o) {
    float dh[3], ds[3];
    int k;
    for (k = 0; k < 3; k++) {
        dh[k] = o->ref[k] - o->home[k];
        ds[k] = o->stall[k] - o->ref[k];
    }
    return dh[0] * dh[0] + dh[1] * dh[1] + dh[2] * dh[2] < 3.0f || ds[0] * ds[0] + ds[1] * ds[1] + ds[2] * ds[2] < 3.0f;
}

/* Into the five slots by the horizontal distance between the places (sub_422720: the first slot it is nearer than, the
   later ones moved down by one when that one held a car; nothing past the fifth). 1 when it went in. */
static int ro_insert(const Bot *b, int id, const float *player, int sid[5], float sd2[5]) {
    float at[3], dx, dz, d2;
    int k, j;
    if (!ro_place(id, player, at)) return 0;
    dx = at[0] - b->cgw[0];
    dz = at[2] - b->cgw[2];
    d2 = dx * dx + dz * dz;
    if (!(d2 < sd2[4])) return 0;
    for (k = 0; k < 5 && !(d2 < sd2[k]); k++) {
    }
    if (k >= 5) return 0;
    if (sd2[k] < 999999.0f)
        for (j = 4; j > k; j--) {
            sid[j] = sid[j - 1];
            sd2[j] = sd2[j - 1];
        }
    sid[k] = id;
    sd2[k] = d2;
    return 1;
}

/* The neighbours (sub_422720, then sub_430A90's filters): from the car's place in the ring, one car behind, one car ahead,
   in turn, every car of the session inserted into the five slots by distance (from behind, two at most), until the five
   are full or the two ways meet; the safety car starts from the car nearest to it on the lap. Then each slot, in order,
   gives a neighbour if its car is not at its garage or its stall and is less than 109.5 m away (12,000 m^2): the
   neighbour's slot, its distance along my heading. A slot that gives none keeps what it measured last (Bot.sl_d,
   Bot.sl_y; near_geom). Until 23 November 2026 the port took the nearest cars within 109.5 m, at most two of them behind
   along my heading, without the cars at their garage or stall or on the grid, and its slots kept nothing. */
static int gather_near(Bot *b, int self, const float *player, float player_speed, Near *out) {
    int sid[5], k, behind = 0, bw, fw, lb = -1, lf = -1, n = 0;
    float sd2[5], fx, fz;
    (void)player_speed;
    for (k = 0; k < 5; k++) {
        sid[k] = -1;
        sd2[k] = 999999.0f;
    }
    if (g_ro_head < 0 || g_ro_n <= 0) return 0;
    if (ro_member(self)) {
        bw = fw = self;
    } else {
        int c = g_ro_head, best = g_ro_head;
        float bd = fabsf(b->ro_s - g_bot[c].ro_s);
        for (c = g_bot[g_ro_head].ro_next; c != g_ro_head; c = g_bot[c].ro_next) {
            float dd = fabsf(b->ro_s - g_bot[c].ro_s);
            if (dd < bd) {
                bd = dd;
                best = c;
            }
        }
        fw = best;
        bw = g_bot[best].ro_prev;
    }
    while (sid[4] < 0) {
        int id;
        if (behind < 2) {
            id = g_bot[bw].ro_next;
            bw = id;
            lb = id;
            if (id == lf) break;
            if (id == self) {
                /* Round the whole ring from behind: the way ahead steps on once, its car not looked at (sub_422720). */
                fw = g_bot[fw].ro_prev;
                lf = fw;
                continue;
            }
            if (ro_insert(b, id, player, sid, sd2)) behind++;
        }
        id = g_bot[fw].ro_prev;
        fw = id;
        lf = id;
        if (id == lb) break;
        ro_insert(b, id, player, sid, sd2);
    }
    heading_fwd(b->yaw, &fx, &fz);
    for (k = 0; k < 5; k++) {
        Near *c = &out[n];
        int id = sid[k];
        if (id < 0 || !(sd2[k] < 12000.0f)) continue;
        memset(c, 0, sizeof(*c));
        if (id == PL_ID && !g_pl_ai) {
            /* The human player while he drives, the pit lane included, but at his garage's spot or his stall (sub_430A90
               reads every car's slot alike). Until 23 November 2026 the port gave the traffic no human player in the
               pits (race.c step_field): the lane's cars drove into him. */
            if (!player || pl_parked_now()) continue;
            c->who = -1;
            memcpy(c->pos, player, sizeof(c->pos));
            memcpy(c->vel, g_player_rival.vel, sizeof(c->vel));
            c->acc = g_player_acc;
            c->pace = 1.0f;
        } else {
            const Bot *o = &g_bot[id];
            if (ro_parked(o)) continue;
            c->who = id;
            memcpy(c->pos, o->cgw, sizeof(c->pos));
            memcpy(c->vel, o->vel, sizeof(c->vel));
            c->acc = o->acc_trend;
            c->pace = o->pace_now > 0 ? o->pace_now : 1.0f;
        }
        c->slot = k;
        c->dist2 = sd2[k];
        c->d = (c->pos[0] - b->cgw[0]) * fx + (c->pos[2] - b->cgw[2]) * fz;
        n++;
    }
    return n;
}

/* What each slot measures of its car (sub_430A90, sub_4212B0): with the other's waypoint found, its place along my
   heading (0x5854: from my CG) and across it, y > 0 on the high latitudes' side, kept in the slot; the d the slot held
   before, for the 7 m rule; its speed along my heading less mine. No waypoint: the slot keeps what it had. Until 23
   November 2026 the port measured y across the waypoint, not my heading. */
static void near_geom(Bot *b, Near *nb, int n) {
    float hx, hz;
    int k;
    heading_fwd(b->yaw, &hx, &hz);
    for (k = 0; k < n; k++) {
        Near *o = &nb[k];
        o->wp = other_wp(b, o->pos, o->d, &o->p);
        if (o->wp < 0) continue;
        /* One expression, the differences never stored on their own (as the game's sub_4212B0 keeps them). */
        o->y = (o->pos[0] - b->cgw[0]) * hz - (o->pos[2] - b->cgw[2]) * hx;
        o->dvh = o->vel[0] * hx + o->vel[2] * hz - b->speed;
        o->d_prev = b->sl_d[o->slot];
        b->sl_d[o->slot] = o->d;
        b->sl_y[o->slot] = o->y;
    }
}

/* The player's car (sub_47FC20: the local player's vehicle, whoever drives it, the AI included). */
static int near_is_pl(const Near *o) {
    return o->who < 0 || o->who == PL_ID;
}

/* The other's own box (its 0x3ECC length and 0x3ED0 width): its vehicle's, the player's car's for the human. */
static const AiVeh *near_veh(const Near *o) {
    return veh_of(o->who >= 0 && o->who <= PL_ID ? &g_bot[o->who] : 0);
}

/* A line latitude x on the other's waypoint's road (sub_420D50 on its waypoint: from its line point, within the road's
   edge on the side of x). */
static int near_onroad(const Near *o, float x) {
    float owl = o->p.width_l > 0.5f ? o->p.width_l : 50.0f, owr = o->p.width_r > 0.5f ? o->p.width_r : 50.0f;
    if (x >= 0) return !(x > owr - o->p.dry);
    return !(x < -(owl + o->p.dry));
}

/* The pit lane (state 9: in the lane, under its limit, on branch 1), spec_peloton 4.10 and 4.7: a pass there
   scores a quarter less 400 or 1000 and a pass at an equal pace is followed, so nobody passes: a car ahead is
   followed. Seen as on the track (five nearest, my 20-waypoint window, the interest window, headings within
   0.8 rad, the other on its road + 1.5 m; a car standing at its stall is not seen). Ahead and within 1.5 m
   sideways: single file 7 m back, ceiling A at v_o + d' - 7 (floor 5 m/s), d' the larger of the straight gap
   and the gap along the lane to its waypoint. With the approach of my stall (+0x57A0: from the pit branch's first
   waypoint, going in, to the stop; not leaving the stall or the garage), gap keeping with a 2 m margin on B (before the
   decision, on the other's speed along my heading) and on A (alongside with my nose ahead, and in the file), with the
   lateral weight 2 when the other has an imposed latitude (+0x5740: it turns into its stall), else 0 (sub_42D9D0).
   Alongside with my nose behind: not more than 10 m/s past it. Before this the lane had no traffic law at all: a car
   braking for its stall was hit by the one behind at the lane limit. Until 18 November 2026 the gap keeping ran only
   within 1.34 K of my own stall, without the lateral weight. */
static float imposed_weight(const Bot *ob) {
    return ob && ob->force_on && ob->force_lat != 0 ? 2.0f : 0;
}

static void pit_file(Bot *b, int self, const float *player, float player_speed, const TrackPoint *me, float clock, float dt) {
    AiVeh *const AV = veh_sel(b);
    Near nb[5];
    float a = b->aggr, v = b->speed, lamL = car_lat(b, me) - me->dry, mh = track_heading(me);
    int n, k, stall = !b->outbound;
    n = gather_near(b, self, player, player_speed, nb);
    near_geom(b, nb, n);
    for (k = 0; k < n; k++) {
        Near *o = &nb[k];
        Opp *r = &b->opp[o->who >= 0 ? o->who : PL_ID];
        const Bot *ob = o->who >= 0 ? &g_bot[o->who] : 0;
        TrackPoint q, w;
        float sx = 0, sz = -1.0f, sl, g = 0, D, kk, dlam, side, Lo = near_veh(o)->len, W = 0.5f * (AV->wid + near_veh(o)->wid);
        int cur, steps, q_o = ob ? ob->queue : 0;
        if (o->wp < 0) continue;
        o->lat = point_lat(&o->p, o->pos);
        if (o->p.next >= 0 && o->p.next != o->wp && wp_line(o->p.next, &q)) {
            sx = q.x - o->p.x;
            sz = q.z - o->p.z;
            sl = sqrtf(sx * sx + sz * sz);
            if (sl > 1.0e-3f) {
                sx /= sl;
                sz /= sl;
            }
        }
        o->v_o = o->vel[0] * sx + o->vel[2] * sz;
        /* The 7 m rule on the slot's own last d (sub_430A90). */
        if (o->d_prev < -7.0f && o->dvh < 0) continue;
        r->last_d = o->d;
        r->last_v = o->v_o;
        /* Along the lane from my waypoint to its waypoint (a car behind me has mine: 0). */
        for (cur = b->wp, steps = 0; cur >= 0 && cur != o->wp && steps < 20 && wp_line(cur, &w); steps++) {
            int nx = (w.next >= 0 && w.next != cur) ? w.next : -1;
            if (nx < 0 || !wp_line(nx, &q)) break;
            g += sqrtf((q.x - w.x) * (q.x - w.x) + (q.y - w.y) * (q.y - w.y) + (q.z - w.z) * (q.z - w.z));
            cur = nx;
        }
        kk = (125.0f - g) * v * 0.00056f;
        if (kk < 1.0f) kk = 1.0f;
        D = kk * (1.0f - 1.3f * (o->v_o - v)) * (2.0f - a) + 2.0f * (float)(ob ? ob->bound_n : 0) + 0.15f * v + 5.0f * (2.0f - a);
        if (D < 20.0f - 10.0f * a) D = 20.0f - 10.0f * a;
        if (g > 1.75f * D) continue;
        if (fabsf(wrap_pi(sim_atan2f(-sx, -sz) - mh)) > 0.8f) continue;
        /* On its road (sub_420D50 on its waypoint, as on the track; until 23 November 2026 the port took 1.5 m more). */
        if (!near_onroad(o, o->lat - o->p.dry)) continue;
        dlam = (o->lat - o->p.dry) - lamL;
        if (o->d <= -AV->len || (near_is_pl(o) && o->d <= 0 && o->d >= -0.8f * a * AV->len)) {
            r->act = 5;
            r->act_until = -1.0f;
            continue;
        }
        if (o->d <= 0) {
            /* Alongside, my nose behind: no drifting past it (the gap across held to y, on its road; as on the track). */
            side = dlam >= 0 ? (dlam >= o->y ? o->y : dlam) : (dlam <= o->y ? o->y : dlam);
            if (near_onroad(o, lamL + side)) lower_cap(&b->cap_a, 1.25f * fabsf(side) + o->dvh + v + 10.0f);
            continue;
        }
        if (o->d <= Lo && fabsf(o->y) >= 0.6f * W) {
            /* Alongside, my nose ahead: only the gap keeping of the approach. */
            if (stall) keep_gap(b, r, o, q_o, o->dvh, 2.0f, imposed_weight(ob), &b->cap_a, clock, dt);
            continue;
        }
        /* Ahead: followed (the gap keeping before the decision reads the slot's speed difference along my heading; the
           one of the file, after it, the other's speed along its waypoint, sub_4251F0). */
        if (stall) keep_gap(b, r, o, q_o, o->dvh, 2.0f, imposed_weight(ob), &b->cap_b, clock, dt);
        r->act = 16;
        r->act_until = clock + 1.0f;
        if (stall) keep_gap(b, r, o, q_o, o->v_o - v, 2.0f, imposed_weight(ob), &b->cap_a, clock, dt);
        /* Within 1.5 m across: the slot's d becomes the larger of the two gaps, no opportunity, and the file (sub_42D9D0;
           until 23 November 2026 the port shut the opportunity whatever the gap across, and kept the d). */
        if (fabsf(o->y) < 1.5f) {
            float dd = sim_fmaxf(o->d, g);
            b->sl_d[o->slot] = dd;
            r->chance = -1.0f;
            r->tight = -1.0f;
            lower_cap(&b->cap_a, o->v_o + dd - 7.0f);
            /* ~Shared Stall Waits A Lap: a car held short of its stall (hold_for_stall), or queued behind one, stands on
               the lane's line, where the game's lane never has a car standing: the file's law (its 5 m/s floor would
               take the car into it) goes down to a standstill behind it, the brake at 0.5 m/s as the hold's, and the
               queue holds in its turn. */
            if (ob && ob->stall_hold && port_on(PORT_SHARED_STALL_WAITS)) {
                float hv = o->v_o + dd - 7.0f;
                if (hv < 0) hv = 0;
                if (!b->stall_hold || hv < b->hold_v) b->hold_v = hv;
                b->stall_hold = 1;
            }
        }
    }
}

/* ~AI Careful In Pit Lane (port.h; the user's request, 23 November 2026: "the cars in the pit lane should pay much more
   attention to the car ahead of them; I am often hit when I slow down to turn into my stall, they do not brake soon
   and hard enough"). The game's lane keeps a car 7 m behind the one ahead with a floor of 5 m/s (pit_file, spec_peloton2
   9.2): behind a car that brakes hard, stops on the lane or turns into its stall, the follower keeps 5 m/s and touches
   it. With the choice a car in the lane keeps, behind every car in its path ahead, the speed from which it could still
   stop CARE_GAP behind it: the safe speed of a leader braking at its limit (Gipps' law), the leader taken to brake with
   all of the follower's walk deceleration b (cars of a series are alike) and the follower with half of it
   (CARE_SHARE: its own full braking, which the pedals' pass A gives as soon as the ceiling is under the car's speed,
   leaves the other half to a leader braking harder, its reaction and the pedals' smoothing), CARE_TAU after the leader
   began. A car heading for its stall (its stop asked and in the lane, the human player's as race.c gives it) is taken
   to stop at its stall's lane point if that comes before its own braking distance: the follower slows before the car
   ahead slows for its stall. In its path: ahead of my place along my heading, within CARE_RANGE, and less than
   the half widths of the two cars plus CARE_SIDE apart across the lane (the latitudes at our waypoints: a car turning
   into its stall leaves my path once its side has cleared mine by that much). A car at its garage's spot or its stall
   (within sqrt 3 m, which the game's pack leaves out: sub_4245B0, sub_424630) counts only while its side is in my path,
   without the clearance: a car standing in its box beside the lane never holds the lane, one left across the lane's
   line is not driven into. The ceiling has no floor and goes to 0 at CARE_GAP; then the brake 1 holds the car (as
   hold_for_stall's). On the pit branch going in before the XPITIN line (the game's state 8, whose pack has a floor of
   0.9 Vp) as in the lane. Read only, the serial controller's step (traffic_step), from the places of this tick. The car
   ahead must also be ahead along the lane (my waypoint's heading): a car behind me in the lane is none I hold for. Until
   26 November 2026 my nose alone said ahead: a car turned round in the lane by a hit at its garage's exit and the car
   behind it each saw the other ahead, both ceilings stayed at 0, and the lane's file stood still behind them for the
   rest of the session (the test word exitpush). */
#define CARE_GAP 7.0f    /* m, place to place: the game's own file distance (sub_42D9D0: v_o + d' - 7) */
#define CARE_SHARE 0.5f  /* of the walk's deceleration b the follower plans its stop on */
#define CARE_TAU 0.1f    /* s: a tick to read the car ahead (0.025 s) and three for the pedals' (3, 2, 1)/6 smoothing */
#define CARE_RANGE 80.0f /* m along my heading: beyond, the lane's limit stops a car within it (27.8 m/s on b/2 >= 6) */
#define CARE_SIDE 0.5f   /* m of side clearance across the lane */
#define CARE_B_MIN 6.0f  /* m/s2: b below it (a corner of the lane) taken as this, a third of a car's full braking */

/* The human player's stall's lane point, kept for the session's AIW and pit (lf_stall_point's search). */
static int g_care_pl_pit = -2, g_care_pl_lp = -1;
static unsigned g_care_lines = ~0u;

static int care_pl_stall_lp(void) {
    float at[3], yaw;
    int pit = g_pl_pit >= 0 ? g_pl_pit : 0;
    if (g_care_pl_pit != g_pl_pit || g_care_lines != track_lines_serial()) {
        TrackPoint p;
        g_care_pl_pit = g_pl_pit;
        g_care_lines = track_lines_serial();
        g_care_pl_lp = -1;
        if (track_pit(pit, at, &yaw)) {
            g_care_pl_lp = nearest_branch(at[0], at[2], 1);
            if (g_care_pl_lp >= 0 && (!wp_line(g_care_pl_lp, &p) || p.branch != 1)) g_care_pl_lp = -1;
        }
    }
    return g_care_pl_lp;
}

static void lane_care(Bot *b, int self, const float *player, const TrackPoint *me) {
    AiVeh *const AV = veh_sel(b);
    float fx, fz, lx, lz, v = b->speed, bl = sim_fmaxf(b->b_dec, CARE_B_MIN), bf = CARE_SHARE * bl, lat_me = point_lat(me, b->cgw),
          cap = 1.0e9f;
    int j;
    heading_fwd(b->yaw, &fx, &fz);
    heading_fwd(track_heading(me), &lx, &lz);
    for (j = -2; j < g_count + 1; j++) {
        const Bot *o = 0;
        const float *pos, *vel;
        float d, dx, dz, lat, vo, travel, s, rad, vc, Lo_w, D = -1.0f;
        int parked;
        TrackPoint q;
        if (j == -2) {
            /* The safety car in the lane. */
            o = sc_bot();
            if (!g_lead.shown || !o->car || o == b) continue;
        } else if (j == -1) {
            /* The player's car: the human's place, or the AI's car while the AI drives it. */
            if (g_no_player || self == PL_ID) continue;
            if (g_pl_ai) {
                o = &g_bot[PL_ID];
                if (!o->car || o->state == ST_GARAGE) continue;
            } else if (!player) {
                continue;
            }
        } else if (j < g_count) {
            o = &g_bot[j];
            if (j == self || !o->car || o->booted || o->state == ST_GARAGE) continue;
        } else {
            continue;
        }
        parked = o ? ro_parked(o) : pl_parked_now();
        pos = o ? o->cgw : player;
        vel = o ? o->vel : g_player_rival.vel;
        dx = pos[0] - b->cgw[0];
        dz = pos[2] - b->cgw[2];
        d = dx * fx + dz * fz;
        if (!(d > 0) || d > CARE_RANGE || fabsf(dx * fz - dz * fx) > 12.0f || !(dx * lx + dz * lz > 0)) continue;
        if (other_wp(b, pos, d, &q) < 0) continue;
        lat = point_lat(&q, pos);
        Lo_w = 0.5f * (AV->wid + (o ? veh_of(o)->wid : g_veh0.wid));
        if (fabsf(lat - lat_me) >= Lo_w + (parked ? 0 : CARE_SIDE)) continue;
        vo = vel[0] * fx + vel[2] * fz;
        if (vo < 0) vo = 0;
        travel = vo * vo / (2.0f * bl);
        /* Heading for its stall: its stall's lane point along the lane. */
        if (o && bot_stop_state(o) == 2 && !o->outbound && o->stop_wp >= 0 && o->wp >= 0) {
            D = lane_d(o->stop_wp) - lane_d(o->wp);
        } else if (!o && g_race.player_stop == 2) {
            int lp = care_pl_stall_lp(), pw = g_bot[PL_ID].ro_wp;
            TrackPoint pp;
            if (lp >= 0 && pw >= 0 && wp_line(pw, &pp) && pp.branch == 1) D = lane_d(lp) - lane_d(pw);
        }
        if (D >= 0 && D < travel) travel = D;
        s = d - CARE_GAP;
        /* Gipps: v <= sqrt((bf tau)^2 + bf (2 (s + T) - v tau)) - bf tau, T the leader's way to its stop. */
        rad = bf * bf * CARE_TAU * CARE_TAU + bf * (2.0f * (s + travel) - v * CARE_TAU);
        vc = rad > 0 ? sqrtf(rad) - bf * CARE_TAU : 0;
        if (vc < 0) vc = 0;
        if (vc < cap) cap = vc;
    }
    if (cap < 1.0e8f) {
        b->care_on = 1;
        b->care_v = cap;
    }
}

/* The draft (sub_425820, spec_peloton 4.10): onto the line of the car ahead. An AI car on my line: done. Else the side
   its line lies on must have 0.1 m free ahead (this tick) and 3 m behind (last tick); the line wanted is its own (the
   outside when it is on outside + 3.5 and I am not on the outside, or on the inside while I am on outside + 3.5), asked
   (0.0075, forced, held 5 s) when a countdown armed at a random 0.5 .. 1.5 s runs out. The player has no line: the
   mean of their last four latitudes sets my bound on their side (pass side +1 or -1); 0 when it cannot. */
static int draft_try(Bot *b, const Near *o, float dc, float clock, float dt) {
    TrackPoint p;
    if (o->who >= 0) {
        const Bot *ob = &g_bot[o->who];
        int their = ob->line, mine = b->line, want, sd;
        float lt, lm;
        if (their == mine) return 1;
        if (!b->aim_ok || !wp_line(b->aim_wp, &p)) return 0;
        lt = line_lat(&p, their);
        lm = line_lat(&p, mine);
        sd = lt > lm ? 1 : 0;
        if (b->gap_av[sd] < 0.1f || b->gap_ar_prev[sd] < 3.0f) return 0;
        want = their;
        if (their == 10 && mine != 9) want = 9;
        if (their == 7 && mine == 10) want = 9;
        if (b->draft_timer <= 0) b->draft_timer = unit_rand() + 0.5f;
        b->draft_timer -= dt;
        if (b->draft_timer <= 0) line_ask(b, want, 0.0075f, 1, 5.0f);
        return 1;
    } else {
        float m = 0.25f * (b->pl_lat[0] + b->pl_lat[1] + b->pl_lat[2] + b->pl_lat[3]);
        float newest = b->pl_lat[(b->pl_lat_i + 3) & 3], oldest = b->pl_lat[b->pl_lat_i & 3];
        (void)clock;
        if (m > 0 && newest >= oldest) {
            b->sigma = 1;
            if (raise_lo(b, m + dc)) return 1;
        } else if (m < 0 && newest <= oldest) {
            b->sigma = -1;
            if (lower_hi(b, m + dc)) return 1;
        }
        b->sigma = 0;
        return 0;
    }
}

/* Following a car ahead with several lines (spec_peloton 4.10): margin -0.15 m for a bumper-to-bumper draft target
   (mode 2), else +0x5880 phi (relax_of); the gap to close e = d - (margin + ((1.05 - a) x its queue + 1) x length); the
   speed v + dv + 0.5 e when too close, v + dv + its acceleration + 0.25 e otherwise, eased toward v + 10 as the other car
   is offset (|y| past 1.5 m); never a braking harder than twice the coasting deceleration off branch 1 (+0x5988); onto A;
   in its state 8 the car counts the queue it is in. The
   held-up counter (shared with the gap keeping's continuity, as in the game) runs while the ceiling holds the car.
   Then the draft: the target changes when another car scores AIDraftStickiness more (1.5 v - the gap beyond a length);
   racing, past the line lock, a car within 20 m becomes the target if the draft works; the target within 25 m keeps it
   (refreshed 0.5 s) unless it is clearly slower (pace x 0.94 above its own, under 15 m) or pits: then, if it pits or a
   car is right behind me, a line change away from the nearest line (0.0075, held 20 s, no other change for 10 s). */
static void multi_follow(Bot *b, Opp *r, Near *o, const Bot *ob, Near *nb, int n, int q_o, float dvp, float phi, float Lo, float dc,
                         float lam, const TrackPoint *me, float clock, float dt) {
    float a = b->aggr, v = b->speed, m = r->mode == 2 ? -0.15f : relax_of(b) * phi, e, vs, w;
    int who = o->who >= 0 ? o->who : PL_ID, racing;
    e = o->d - (m + ((1.05f - a) * (float)q_o + 1.0f) * Lo);
    vs = e <= 0 ? v + dvp + 0.5f * e : v + dvp + o->acc + 0.25f * e;
    w = 0.6667f * sim_fmaxf(0, fabsf(o->y) - 1.5f);
    if (w > 1.0f) w = 1.0f;
    vs = w * (v + 10.0f) + (1.0f - w) * vs;
    if (me->branch != 1) {
        float coast = PT->ok && PT->m > 1.0f ? PT->kt * v * v / PT->m : 0.05f;
        if (vs < v - 2.0f * sim_fmaxf(0.05f, coast) * dt) vs = v - 2.0f * sim_fmaxf(0.05f, coast) * dt;
    }
    if (bot_state8(b) && vs < v && b->queue < q_o + 1) b->queue = q_o + 1;
    lower_cap(&b->cap_a, vs);
    if (vs - v < 0.5f * sim_fmaxf(b->a_m, 0.1f)) r->adv_cont += dt;
    else r->adv_cont -= dt;
    if (o->who < 0) {
        b->pl_lat[b->pl_lat_i & 3] = o->lat - o->p.dry;
        b->pl_lat_i++;
    }
    /* Target change: another car that scores AIDraftStickiness more. */
    if (b->draft >= 0 && b->draft != who && clock > b->draft_lock && o->d < 20.0f) {
        const Opp *c = &b->opp[b->draft];
        float den = sim_fmaxf(1.0f, Lo - 1.0f);
        float sr = 1.5f * o->v_o - sim_fmaxf(0, o->d - Lo) / den, sc = 1.5f * c->last_v - sim_fmaxf(0, c->last_d - Lo) / den;
        if (sr > sc + g_draft_stick) {
            b->draft = -1;
            b->draft_lock = clock + 2.5f;
        }
    }
    racing = b->state == ST_TRACK && !b->yel && !b->form && !b->keep_file && !b->want_pit;
    if (!racing || clock <= b->line_lock) return;
    if (b->draft < 0 && o->d < 20.0f) {
        if (draft_try(b, o, dc, clock, dt)) {
            b->draft = who;
            r->adv_cont = 0;
            r->mode = game_rand() % 100 == 0 ? 2 : 1;
            if (o->who < 0) {
                int k;
                for (k = 0; k < 4; k++) b->pl_lat[k] = o->lat - o->p.dry;
            }
            b->draft_until = clock + 0.5f;
        }
    } else if (b->draft == who && o->d < 25.0f) {
        int slow = ob && b->pace_now * 0.94f > ob->pace_now && o->d < 15.0f, pits = ob && bot_state8(ob);
        b->draft_until = clock + 0.5f;
        if (!slow && !pits) {
            if (!draft_try(b, o, dc, clock, dt)) b->draft = -1;
        } else {
            int behind = 0, k;
            /* Each of the five slots' last measure, whatever it holds now (sub_42D9D0). */
            for (k = 0; k < 5; k++) {
                if (b->sl_d[k] < -5.0f && fabsf(b->sl_y[k]) < 2.0f) behind = 1;
            }
            (void)nb;
            (void)n;
            if (pits || behind) {
                int nm = nearest_mode(me, lam), tgt = 0;
                if (nm == 7 || nm == 10) tgt = 9;
                else if (nm == 9) tgt = 7;
                else if (nm == 8) tgt = clock > b->side_lo ? 7 : (clock > b->side_hi ? 9 : 0);
                if (tgt && line_ask(b, tgt, 0.0075f, 0, 20.0f)) b->line_lock = clock + 10.0f;
            }
        }
    }
}

/* One step of traffic for a car on the track. Resets the ceilings and bounds, then reacts to each
   neighbour by its place: behind, alongside (nose ahead or behind), or ahead. */
static void traffic_step(Bot *b, int self, const float *player, float player_speed, float clock, float dt) {
    AiVeh *const AV = veh_sel(b);
    Near nb[5];
    TrackPoint me, pc;
    float a = b->aggr, v = b->speed, lam, lamL, dc, relax;
    int n, k, no_pass = g_yel.state == 1 && g_yel.freeze, lane8 = lane_state8(b), st8 = bot_state8(b), approach, inlane;
    /* Past the XPITOUT line, still on the pit branch: the game's state 6 (event 5 of sub_4292C0), the track's pack. */
    int lane6 = b->state == ST_PIT && b->lane_out;
    b->cap_a = 500.0f;
    b->cap_b = 999999.0f;
    b->queue = 0;
    b->care_on = 0;
    /* The ceilings' floor 0.9 Vp all through the state 8 (sub_42C020 case 8): on the track and on the pit branch until
       the XPITIN line; 5 m/s otherwise (the lane's state 9 included). */
    g_cap_floor = ((b->state == ST_TRACK && b->want_pit) || lane8) && 0.9f * g_pit_ms > 5.0f ? 0.9f * g_pit_ms : 5.0f;
    /* The state 8 on the track (or without a stall, sub_42C020 case 8) writes 4 into +0x5880 at each tick. */
    if ((b->state == ST_TRACK && st8) || (lane8 && st8 && b->stop_wp < 0)) b->relax4 = 1;
    relax = relax_of(b);
    b->bound_n = 0;
    b->sigma_tick = 0;
    b->o1_lo = -1.0e6f;
    b->o1_hi = 1.0e6f;
    if (clock > b->sigma_until) b->sigma = 0;
    /* Several lines: the free lateral gaps start at 99999 m each tick, the last tick's kept (spec_peloton 4.4). */
    for (k = 0; k < 2; k++) {
        b->gap_av_prev[k] = b->gap_av[k];
        b->gap_ar_prev[k] = b->gap_ar[k];
        b->gap_av[k] = b->gap_ar[k] = 99999.0f;
    }
    /* A car from the track on the pit branch before the XPITIN line is the game's state 8: the track's peloton (below),
       not the lane's file (pit_file, state 9). Past the XPITOUT line the car is in the game's state 6 (or the caution's
       21) until its branch meets the main loop: the track's peloton too (sub_42D9D0 runs for every car in those states,
       whatever its branch), its overtaking speed V_c x 0.75 on branch 1. Until 21 November 2026 the port had no peloton
       between that line and the end of the branch: the car coming out of the lane saw none of the track's cars, and
       touched them as it joined the track. */
    /* No caution pending: no partner (sub_42D260, every tick, after the pack; nothing reads it before the next pack). */
    if (g_yel.state != 1) b->partner = 0;
    if ((b->state != ST_TRACK && !lane8 && !lane6) || b->rec != REC_NONE || b->retired || b->wp < 0 || !wp_line(b->wp, &me)) {
        b->lo_b = -1.0e6f;
        b->hi_b = 1.0e6f;
        b->rmin = b->bmin = -1.0e6f;
        b->rmax = b->bmax = 1.0e6f;
        b->band_lo_e = -1.0e6f;
        b->band_hi_e = 1.0e6f;
        b->lo_prev = b->lo_b;
        b->hi_prev = b->hi_b;
        if (b->state == ST_PIT && pit_limited(b) && b->rec == REC_NONE && !b->retired && b->wp >= 0 && wp_line(b->wp, &me) &&
            me.branch == 1) {
            pit_file(b, self, player, player_speed, &me, clock, dt);
            if (port_on(PORT_AI_CAREFUL_IN_LANE)) lane_care(b, self, player, &me);
        }
        return;
    }
    /* The lane's two flags of the peloton (sub_42D9D0): the approach of my stall (+0x57A0, from the pit branch's first
       waypoint on, going in) and my current waypoint on branch 1 (+0x5988). */
    approach = lane8;
    inlane = me.branch == 1;
    /* Latitudes here are line latitudes (from each waypoint's line point); bounds go back to the aimed
       waypoint's frame with its dry latitude. */
    dc = (b->aim_ok && wp_line(b->aim_wp, &pc)) ? pc.dry : me.dry;
    aim_bounds(b);
    /* Bounds held from the last tick (0.1 m looser) while a car is alongside on that side; held bounds that
       crossed meet at their middle. */
    if (clock < b->side_lo && clock < b->side_hi && b->hi_prev < b->lo_prev) b->lo_prev = b->hi_prev = 0.5f * (b->hi_prev + b->lo_prev);
    if (clock < b->side_lo) raise_lo(b, b->lo_prev + dc);
    if (clock < b->side_hi) lower_hi(b, b->hi_prev + dc);
    lam = car_lat(b, &me);
    lamL = lam - me.dry;
    n = gather_near(b, self, player, player_speed, nb);
    near_geom(b, nb, n);
    if (b->form == 17 || b->form == 24 || b->form == 25 || b->yel == 14 || b->yel == 21 || b->yel == 22) {
        /* The modes of the formations and of the caution (spec_peloton 4.2, 4.13; sub_42D9D0, sub_428A00): a car ahead
           heading for the pits still makes the outside line preferred for 90 s; then nothing more before a standing
           start (24, 25), and for the rolling formation (17), the pits asked under a caution (14) and the queue (21, 22)
           the anti-contact rule alone, for a car ahead that overlaps (|y| under 1.1 x the mean of the two widths):
           - the gap behind it toward B (margin 2 m, lateral weight 1);
           - in the queue, the first file's mode (22) when it is in the second file and after me in the queue's order,
             or, without ultracarefulyellow, when its A is under 0.6 x mine (the mode's) while I run faster than B;
           - when it closes faster than 1.5 m/s with the contact in less than 2 s, 3 m kept from it on its side. */
        int ac = b->form == 17 || b->yel == 14 || b->yel == 21 || b->yel == 22, q_me = queue_index(self);
        for (k = 0; k < n; k++) {
            Near *o = &nb[k];
            Opp *r = &b->opp[o->who >= 0 ? o->who : PL_ID];
            const Bot *ob = o->who >= 0 ? &g_bot[o->who] : 0;
            int e = o->who >= 0 ? o->who : FORM_PLAYER;
            if (o->wp < 0) continue;
            {
                TrackPoint q;
                float sx = 0, sz = -1, sl;
                if (o->p.next >= 0 && wp_line(o->p.next, &q)) {
                    sx = q.x - o->p.x;
                    sz = q.z - o->p.z;
                    sl = sqrtf(sx * sx + sz * sz);
                    if (sl > 1.0e-3f) {
                        sx /= sl;
                        sz /= sl;
                    }
                }
                o->v_o = o->vel[0] * sx + o->vel[2] * sz;
            }
            /* A slot whose car was more than 7 m behind at its last measure and that is slower now is left out
               (sub_430A90: the slot's own d, whichever car it held then). */
            if (o->d_prev < -7.0f && o->dvh < 0) continue;
            if (ob && bot_state8(ob)) {
                b->pref = 9;
                b->pref_next = clock + 90.0f;
            }
            if (!ac) continue;
            if (!(o->d > 0 && fabsf(o->y) < 0.55f * (AV->wid + veh_of(ob)->wid))) continue;
            keep_gap(b, r, o, ob ? ob->queue : 0, o->v_o - v, 2.0f, 1.0f, &b->cap_b, clock, dt);
            {
                /* The other's A: its last tick's; the player's car, 500 unless the AI drove it (reset with the
                   session, sub_4304B0). Mode 22 replaces the mode the car had: a car of the rolling formation leaves
                   it (22, then 7 at its next tick: no caution), a car going to the pits under the caution loses that
                   mode (its way to the lane stays: want_pit). */
                float ao = ob ? ob->cap_a : (g_bot[PL_ID].car ? g_bot[PL_ID].cap_a : 500.0f);
                if ((queue_index(e) > q_me && file_index(e, 1) >= 0) || (!g_ucy && 0.6f * b->a_mode > ao && v > b->cap_b)) {
                    if (b->form == 17) {
                        b->form = 0;
                        b->left_form = 1;
                    }
                    b->yel = 22;
                }
            }
            if (o->dvh < -1.5f && o->d / -o->dvh < 2.0f) {
                if (o->y >= 0) lower_hi(b, lamL + o->y - 3.0f + dc);
                else raise_lo(b, lamL + o->y + 3.0f + dc);
            }
        }
        n = 0;
    }
    for (k = 0; k < n; k++) {
        Near *o = &nb[k];
        Opp *r = &b->opp[o->who >= 0 ? o->who : PL_ID];
        const Bot *ob = o->who >= 0 ? &g_bot[o->who] : 0;
        /* The other's own length and the mean of the two widths (sub_42D9D0: its 0x3ECC, 0x3ED0; until 23 November 2026
           the port took mine for both). */
        float g, D, kk, C, Cs, dlam, olatL, W = 0.5f * (AV->wid + near_veh(o)->wid), Lo = near_veh(o)->len;
        float sl, oh, mh;
        int rel, beside0, partner, nb_o = ob ? ob->bound_n : 0, q_o = ob ? ob->queue : 0;
        if (o->wp < 0) continue;
        o->lat = point_lat(&o->p, o->pos);
        olatL = o->lat - o->p.dry;
        {
            TrackPoint q;
            float sx = 0, sz = -1;
            if (o->p.next >= 0 && wp_line(o->p.next, &q)) {
                sx = q.x - o->p.x;
                sz = q.z - o->p.z;
                sl = sqrtf(sx * sx + sz * sz);
                if (sl > 1.0e-3f) { sx /= sl; sz /= sl; }
            }
            o->v_o = o->vel[0] * sx + o->vel[2] * sz;
            if (st8) {
                /* In my state 8 the other's speed along its waypoint is taken one second ahead: its velocity plus its
                   physics' acceleration (sub_4210F0 with 1 s, sub_430A90). */
                const float *ac = ob ? ob->acc : g_pl_gacc;
                o->v_o += ac[0] * sx + ac[2] * sz;
            }
            oh = sim_atan2f(-sx, -sz);
        }
        o->lat_dot = o->vel[0] * o->p.px + o->vel[2] * o->p.pz;
        /* A slot whose car was more than 7 m behind at its last measure and that is slower now is left out (sub_430A90:
           the slot's own d, whichever car it held then; until 23 November 2026 the port kept that d per car). */
        if (o->d_prev < -7.0f && o->dvh < 0) continue;
        /* What it remembers of the other: its speed and its distance (R.v_o, R.d; sub_42D9D0 before the window). */
        r->last_d = o->d;
        r->last_v = o->v_o;
        /* Interest window along the lap. */
        g = o->p.along - me.along;
        {
            float lap = track_lap_length();
            if (lap > 1.0f) {
                if (g > 0.5f * lap) g -= lap;
                if (g < -0.5f * lap) g += lap;
            }
        }
        if (g >= 0) {
            /* Less the distance the step counts from the waypoint last passed (0x586C, g of the slot: from the car's
               point R, sub_42D9D0 at 0x42DC64's neighbourhood); until 19 November 2026 (evening) the port took the
               distance of the car's origin to its current waypoint's line. */
            float qx = b->ref[0] - b->pass_q[0], qy = b->ref[1] - b->pass_q[1], qz = b->ref[2] - b->pass_q[2];
            g -= sqrtf(qx * qx + qy * qy + qz * qz);
            if (g < 0) g = 0;
        }
        kk = (125.0f - g) * v * 0.00056f;
        if (kk < 1.0f) kk = 1.0f;
        D = kk * (1.0f - 1.3f * (o->v_o - v)) * (2.0f - a) + 2.0f * (float)nb_o + 0.15f * v + 5.0f * (2.0f - a);
        if (D < 20.0f - 10.0f * a) D = 20.0f - 10.0f * a;
        if (g > 1.75f * D) continue;
        mh = track_heading(&me);
        if (fabsf(wrap_pi(oh - mh)) > 0.8f) continue;
        if (!near_onroad(o, olatL)) continue;
        C = 1.5f * W + 1.0f - a + 10.0f * wp_curv(o->wp);
        Cs = 1.5f * W - a;
        dlam = olatL - lamL;
        /* Place relative to me; the player's car (whoever drives it, sub_47FC20) is behind while its nose is less than
           0.8 a of my length behind mine. */
        if (o->d <= -AV->len) rel = 3;
        else if (o->d <= 0) rel = (near_is_pl(o) && o->d >= -0.8f * a * AV->len) ? 3 : 1;
        else if (o->d <= Lo && fabsf(o->y) >= 0.6f * W) rel = 0;
        else rel = 2;
        /* Seen alongside at an earlier tick (the flag is set below, alongside): no more past 0x5880 + its length; the side
           timers from that flag as it was, this tick's clearing too (sub_42D9D0; until 23 November 2026 the port set the
           flag first and gave no timer at its clearing). */
        beside0 = r->beside;
        if (r->beside && fabsf(o->d) > relax + Lo) r->beside = 0;
        if (g_lines > 1) {
            /* Free lateral gaps ahead and behind on each side, from the cars 0.75 W .. 7 m to the side. */
            if (fabsf(o->y) > 0.75f * W && fabsf(o->y) < 7.0f && fabsf(o->y) > 0.5f) {
                int sd = o->y > 0 ? 1 : 0;
                if (o->d > 0) b->gap_av[sd] = sim_fminf(b->gap_av[sd], o->d <= Lo ? 0 : o->d - Lo);
                else b->gap_ar[sd] = sim_fminf(b->gap_ar[sd], o->d >= -AV->len ? 0 : -AV->len - o->d);
            }
            /* A car heading for the pits (its state 8, on the track or on the pit branch): the outside line is preferred
               for 90 s (spec_peloton 4.2). */
            if (ob && bot_state8(ob) && !st8) {
                b->pref = 9;
                b->pref_next = clock + 90.0f;
            }
        }
        if (beside0) {
            float olo = ob ? ob->side_lo : 0, ohi = ob ? ob->side_hi : 0;
            if (o->y > 0.25f * W && o->y < 2.75f * W) b->side_hi = sim_fmaxf(clock + 1.0f, ohi + 1.0f);
            if (o->y < -0.25f * W && o->y > -2.75f * W) b->side_lo = sim_fmaxf(clock + 1.0f, olo + 1.0f);
        }
        /* The partner under a pending caution (sub_42D9D0, 0x5ACC): while a caution with the order frozen is pending, the
           first car met ahead or alongside with my nose ahead becomes my partner, kept until no caution is pending; its gap
           is kept with a 2 m margin whatever our places: on B while it is ahead (as the approach of my stall), on A while
           it is alongside or behind (behind: also off the pit branch only, 0x5988), so a car that got past its partner
           drops back behind it. Until 23 November 2026 the port had no partner. */
        partner = b->partner == (o->who >= 0 ? o->who : PL_ID) + 1;
        if ((rel == 0 || rel == 2) && g_yel.state == 1 && g_yel.freeze && !b->partner) {
            b->partner = (o->who >= 0 ? o->who : PL_ID) + 1;
            partner = 1;
        }
        if (rel == 3) {
            if (partner && !inlane) keep_gap(b, r, o, q_o, o->dvh, 2.0f, imposed_weight(ob), &b->cap_a, clock, dt);
            r->act = 5;
            r->act_until = -1.0f;
            continue;
        }
        if (rel == 0 || rel == 1) {
            /* Alongside (sub_42D9D0). Nose behind: the gap across counted no farther than its place y (the gap to its
               line held to y: the smaller on its side); no more than 10 m/s past it and 1.25 x that gap, where my
               latitude plus the gap is on its road. The side is the one of y; inside the band 0.5 W .. 2.75 W of the
               gap (nose behind) or of y (nose ahead), the timer of that side, and with one line the bound at the
               other's latitude less (more) the share rho of my free half road on the other side x C (sub_422D90, until
               23 November 2026 the port took 1), the offset never aimed past it. Nose ahead, on the high side wherever
               it is and on the low side inside the band: no room left for that bound in the far band, drop back behind
               it. Until 23 November 2026 the port held the gap across by |y| with the gap's sign, tested the road with the
               other's latitude on my waypoint, dropped back on the low side outside the band too, and set the timers
               only from the flag. */
            float side = o->y;
            if (rel == 1) side = dlam >= 0 ? (dlam >= o->y ? o->y : dlam) : (dlam <= o->y ? o->y : dlam);
            r->beside = 1;
            /* Alongside with my nose ahead, with the approach of my stall or my partner: gap keeping on A, margin 2 m; with
               my nose behind, my partner without the approach (sub_42D9D0). */
            if (rel == 0 && (approach || partner)) keep_gap(b, r, o, q_o, o->dvh, 2.0f, imposed_weight(ob), &b->cap_a, clock, dt);
            if (rel == 1 && partner && !approach) keep_gap(b, r, o, q_o, o->dvh, 2.0f, imposed_weight(ob), &b->cap_a, clock, dt);
            if (rel == 1 && near_onroad(o, lamL + side)) lower_cap(&b->cap_a, 1.25f * fabsf(side) + o->dvh + v + 10.0f);
            if (o->y >= 0) {
                float x = olatL - b->rho_lo * C;
                if (rel == 0 && x + dc < b->rmin) lower_cap(&b->cap_a, o->v_o - 0.2f);
                if (side > 0.5f * W && 2.75f * W > side) {
                    float cap_o1 = o->y + lamL - (b->lam_line - dc);
                    b->side_hi = sim_fmaxf(clock + 1.0f, (ob ? ob->side_hi : 0) + 1.0f);
                    /* One line: the bound; two: the inside line, forced, held 5 s; more: one line in from the nearest. */
                    if (g_lines <= 1) {
                        lower_hi(b, x + dc);
                    } else if (g_lines == 2) {
                        line_ask(b, 7, 0.005f, 1, 5.0f);
                    } else {
                        int nm = nearest_mode(&me, lam);
                        if (nm == 9 && b->line > 7) line_ask(b, 7, 0.0075f, 0, 20.0f);
                        else if (nm == 10 && b->line > 9) line_ask(b, 9, 0.0075f, 0, 20.0f);
                    }
                    if (cap_o1 < b->o1_hi) b->o1_hi = cap_o1;
                }
            } else if (side < -0.5f * W && -2.75f * W < side) {
                float x = olatL + b->rho_hi * C, cap_o1 = o->y + lamL - (b->lam_line - dc);
                b->side_lo = sim_fmaxf(clock + 1.0f, (ob ? ob->side_lo : 0) + 1.0f);
                if (rel == 0 && x + dc > b->rmax) lower_cap(&b->cap_a, o->v_o - 0.2f);
                if (g_lines <= 1) {
                    raise_lo(b, x + dc);
                } else if (g_lines == 2) {
                    line_ask(b, 9, 0.005f, 1, 5.0f);
                } else {
                    int nm = nearest_mode(&me, lam);
                    if (nm == 7 && b->line < 9) line_ask(b, 9, 0.0075f, 0, 20.0f);
                    else if (nm == 9 && b->line < 10) line_ask(b, 10, 0.0075f, 0, 20.0f);
                }
                if (cap_o1 > b->o1_lo) b->o1_lo = cap_o1;
            }
            continue;
        }
        /* Ahead. */
        {
            float de = o->d - 0.6f * a * Lo, dvp = o->v_o - v, vc, prof, V, K = 1.0f, olatLp = olatL, dlamP;
            int cand, decide;
            /* With the approach of my stall (on the pit branch, state 8 before the XPITIN line): gap keeping on B, margin
               2 m, before the decision, on the slot's speed difference along my heading; lateral weight 2 when the other
               has an imposed latitude (it turns into its stall), else 0 (sub_42D9D0, sub_4251F0); the same with my partner
               under a pending caution. */
            if (approach || partner) keep_gap(b, r, o, q_o, o->dvh, 2.0f, imposed_weight(ob), &b->cap_b, clock, dt);
            /* Candidate (sub_42D9D0; manual, "AI: the neighbour slots, the overtaking candidate and the opportunity's
               cancellation"): my maximum power over mass (the field +14332 of the last build of my tables; F) above
               1/0.96 of the other's, with K = 2 F / F_o - 1; or above 1/0.99 of it with my pace above 1/0.92 of its own;
               an open opportunity (K = 5); the player's car (whoever drives it) slower along its track than its
               expected speed; never with the planner's margin under 5 m/s, never when closing at under -0.1 m/s. Until 23
               November 2026 the port had neither of the first two (K 1). */
            {
                float F = ai_power_weight(self == PL_ID ? -1 : self), Fo = ai_power_weight(near_is_pl(o) ? -1 : o->who);
                cand = 0.96f * F > Fo;
                K = 2.0f * (F / Fo) - 1.0f;
                if (0.99f * F > Fo && 0.92f * b->pace_now > o->pace) cand = 1;
            }
            if (clock < r->chance) {
                cand = 1;
                K = 5.0f;
            }
            if (near_is_pl(o) && o->v_o < g_pl_ep) cand = 1;
            if (b->margin_h < 5.0f) cand = 0;
            prof = (AV->walk_v && o->wp < g_geo_n) ? AV->walk_v[o->wp] : ((o->wp < AV->lim_n && AV->lim) ? AV->lim[o->wp] : AV->top);
            vc = 0.5f * (sim_fminf(prof + b->margin_h, v) + v) - o->v_o;
            if (st8) vc = vc - 3.0f > 0 ? vc - 3.0f : 0;
            /* With several driving lines, a quarter of the drag the wake takes away (sub_42D9D0 at 0x42E9CB; drafting). */
            if (g_lines > 1 && vc > 0.0001f) vc -= 0.25f * drafting(b, PT);
            if (vc < -0.1f) cand = 0;
            if (vc > 0.001f && de / vc < 1.0f) olatLp += de / vc * o->lat_dot;
            dlamP = olatLp - lamL;
            decide = r->act_until < 0 || (r->act == 16 && (cand || dvp < 0)) || r->act == 0 || r->act == 5;
            if (decide) {
                float s_lo, s_hi, lat_lo, lat_hi, tau_lo, tau_hi, rat_lo, rat_hi, use, uw[4];
                int j, ok_lo, ok_hi;
                /* The tyres' use s: the larger of the front and the rear pair's mean demand u at the car's last pass, as
                   the tick writes them before the walk (+0x3E7C, +0x3E80; sub_42D9D0 reads them, spec_peloton 4.7 point
                   10). Until 18 November 2026 the port took the slip reaction's front blend of the last tick. */
                phys_wheel_use(uw);
                use = sim_fmaxf(0.5f * (uw[0] + uw[1]), 0.5f * (uw[2] + uw[3]));
                /* The restraint on the stored advantage, with a braking in sight of the planner: its last step of the
                   limit under -15 m/s or its braking point (+0x3EE0, +0x56DC; sub_42D9D0). Until 23 November 2026 the port
                   took the planner's margin under 0. */
                if (vc > 0 && r->adv_max > 0.1f && (b->walk_dl < -15.0 || b->brk_on)) vc = 0.5f * (vc + sim_fminf(r->adv_max, b->margin_h));
                /* In the state 6 on branch 1 (+0x5988, the current waypoint's branch): x 0.75 (sub_42D9D0, spec_peloton
                   4.7 point 3). */
                if (inlane && !st8 && !b->form && b->yel == 0) vc *= 0.75f;
                lat_lo = sim_fminf(olatLp - C, lamL);
                lat_hi = sim_fmaxf(olatLp + C, lamL);
                /* 550 m with the other off its road at its predicted latitude (sub_42D9D0, sub_420D50). */
                s_lo = near_onroad(o, olatLp) ? free_ahead(b->wp, lat_lo) : 550.0f;
                s_hi = near_onroad(o, olatLp) ? free_ahead(b->wp, lat_hi) : 550.0f;
                /* A car beside me (|d| under my length) on that side, nearer than the move, closes the side: each other
                   slot's last measure, whatever the slot holds now (sub_42D9D0; until 23 November 2026 the port looked
                   at the neighbours of this tick already met in its loop). */
                for (j = 0; j < 5; j++) {
                    if (j == o->slot || fabsf(b->sl_d[j]) >= AV->len) continue;
                    if (b->sl_y[j] < 0 && lat_lo - lamL < b->sl_y[j]) s_lo = 0;
                    if (b->sl_y[j] > 0 && lat_hi - lamL > b->sl_y[j]) s_hi = 0;
                }
                if (ob) {
                    s_lo -= 75.0f * sim_fmaxf(0, ob->side_lo - clock);
                    s_hi -= 75.0f * sim_fmaxf(0, ob->side_hi - clock);
                }
                if (dlamP < 0) s_lo *= 1.0f - 0.2222f * sim_fminf(-dlamP, 4.5f);
                if (dlamP > 0) s_hi *= 1.0f - 0.2222f * sim_fminf(dlamP, 4.5f);
                use = use > 1.0f ? 1.0f : use;
                s_lo *= sim_fmaxf(0, 1.0f - use);
                s_hi *= sim_fmaxf(0, 1.0f - use);
                /* One line: the corner indicator of the last braking walk (+0x3ED8, double; sub_42D9D0). Until 23 November
                   2026 the port summed the road's own bend ahead (bend_ahead). */
                if (g_lines <= 1) {
                    if (b->bend_all < -(double)0.05f) s_hi *= 0.4f;
                    if (b->bend_all > (double)0.05f) s_lo *= 0.4f;
                }
                if (clock < b->side_lo && dlam > -2.0f) s_lo = 0;
                if (clock < b->side_hi && dlam < 2.0f) s_hi = 0;
                V = cand ? (vc > K ? vc : K) : vc;
                if (ob && (clock < ob->side_lo || clock < ob->side_hi)) {
                    s_lo *= 0.5f;
                    s_hi *= 0.5f;
                }
                if (approach && inlane) {
                    /* In the lane with the approach of my stall (state 8 on branch 1; the state 9 has its file, pit_file):
                       a quarter of each score, then 1000 off the stall's side (the high one when its latitude off the
                       lane is 0 or more), or 400 off both without a stall (sub_42D9D0). */
                    TrackPoint sw;
                    s_lo *= 0.25f;
                    s_hi *= 0.25f;
                    if (b->stop_wp >= 0 && wp_line(b->stop_wp, &sw)) {
                        if (point_lat(&sw, b->stall) >= 0) s_hi -= 1000.0f;
                        else s_lo -= 1000.0f;
                    } else {
                        s_lo -= 400.0f;
                        s_hi -= 400.0f;
                    }
                }
                ok_lo = ok_hi = 0;
                if (V > 0.001f) {
                    tau_hi = (sim_fmaxf(0, dlam + Cs) + de) / V;
                    rat_hi = s_hi / sim_fmaxf(0.001f, v - dlam);
                    tau_lo = (sim_fmaxf(0, Cs - dlam) + de) / V;
                    rat_lo = s_lo / sim_fmaxf(0.001f, v + dlam);
                    ok_hi = tau_hi > 0 && tau_hi < 3.5f && s_hi > 10.0f && rat_hi > tau_hi;
                    ok_lo = tau_lo > 0 && tau_lo < 3.5f && s_lo > 0 && rat_lo > tau_lo;
                }
                (void)dlamP;
                if (ok_hi && (!ok_lo || s_hi >= s_lo)) {
                    r->act = 1;
                    r->act_until = clock + 5.0f * a;
                } else if (ok_lo) {
                    r->act = 2;
                    r->act_until = clock + 5.0f * a;
                } else {
                    r->act = 16;
                    r->act_until = clock + 1.0f;
                }
            }
            /* Under a pending caution with the order frozen, a car ahead above 10 m/s is followed, never passed (the
               queue's own modes never come here: the anti-contact rule above). */
            if (no_pass && o->v_o > 10.0f) {
                r->act = 16;
                r->act_until = clock + 1.0f;
            }
            /* Several lines: an AI car not much slower and straight ahead is followed (the draft passes it). */
            if (g_lines > 1 && ob && !cand && b->pace_now > ob->pace_now && fabsf(o->y) < 2.0f) {
                r->act = 16;
                r->act_until = clock + 1.0f;
            }
            if (r->act == 1 || r->act == 2) {
                int s = r->act == 1 ? 1 : -1;
                float kl;
                int conflict = ob && ob->sigma_tick == s;
                /* Several lines: an other car that speeds up is looked at again next tick. */
                if (g_lines > 1 && dvp > 1.0f) r->act_until = -1.0f;
                b->sigma = s;
                b->sigma_until = clock + a + 1.0f;
                if (!conflict) b->sigma_tick = s;
                /* Ceiling (when my latitude plus the gap, the other's, is on its road) and bound, also on a conflict, then
                   the follow; given up (decided again) when the share of my free half road on that side is under 0.6
                   (sub_42D9D0, sub_422D90). Until 23 November 2026 the port tested the other's latitude on my waypoint's
                   road and gave up never. */
                kl = s < 0 ? sim_fmaxf(0, dlam / C) : sim_fmaxf(0, -dlam / C);
                if (near_onroad(o, olatL)) {
                    if (o->d <= Lo * (1.0f - 0.5f * dvp)) lower_cap(&b->cap_b, o->v_o + 1.0f + kl * ((s < 0 ? 0.5f * o->d : o->d) + 10.0f));
                    else lower_cap(&b->cap_b, o->v_o + sim_fmaxf(10.0f, 0.5f * o->d));
                }
                if (conflict) {
                    r->act = 16;
                    r->act_until = clock + 1.0f;
                }
                {
                    int moved = s < 0 ? lower_hi(b, olatL - C + dc) : raise_lo(b, olatL + C + dc);
                    if (s < 0 ? b->rho_lo < 0.6f : b->rho_hi < 0.6f) r->act_until = -1.0f;
                    if (moved) b->bound_n++;
                }
            }
            if (r->act == 16) {
                float vt = AV->vmin > 1.0f ? AV->vmin : 1.0f, phi = (v - 0.5f * vt) / (1.5f * vt);
                if (phi < 0) phi = 0;
                if (phi > 1.0f) phi = 1.0f;
                r->chance = -1.0f;
                if (g_lines <= 1) keep_gap(b, r, o, q_o, dvp, relax * phi, (no_pass && o->v_o > 10.0f) ? 0 : 1.0f, &b->cap_b, clock, dt);
                else multi_follow(b, r, o, ob, nb, n, q_o, dvp, phi, Lo, dc, lam, &me, clock, dt);
            }
        }
    }
    b->lo_prev = b->lo_b - 0.1f - dc;
    b->hi_prev = b->hi_b + 0.1f - dc;
    /* A draft target not refreshed this tick is forgotten. */
    if (b->draft >= 0 && clock > b->draft_until) b->draft = -1;
    /* ~AI Careful In Pit Lane: on the pit branch going in before the XPITIN line too (the game's state 8 there), where
       the pack's floor is 0.9 Vp. */
    if (lane8 && inlane && port_on(PORT_AI_CAREFUL_IN_LANE)) lane_care(b, self, player, &me);
}

/* Standing start, once per race at the green. The front row keeps its latitude. Each later row aims
   2 m to one side of the nearer lane of the row ahead: a coin picks the side to try first, a lane is
   taken only inside 3 m of the car and on the road, else the car keeps its own latitude. The lanes of
   a row are the references of the next. The offset holds 100 m, then fades (see ai_update). */
static void start_lanes(const float *player, float clock) {
    int idx[g_count + 1], grid[g_count + 1];
    float lat[g_count + 1], lo[g_count + 1], hi[g_count + 1], lane[g_count + 1], dry[g_count + 1];
    float refs[2];
    int n = 0, nref = 0, i, j;
    for (i = -1; i < g_count && n < g_count + 1; i++) {
        const float *pos;
        TrackPoint p;
        int wp, g;
        if (i < 0) {
            if (!player || g_race.player_grid < 0) continue;
            pos = player;
            g = g_race.player_grid + 1;
            wp = nearest_branch(pos[0], pos[2], 0);
        } else {
            if (g_bot[i].state != ST_GRID || g_bot[i].grid <= 0) continue;
            pos = g_bot[i].pos;
            g = g_bot[i].grid;
            wp = ahead_of(&g_bot[i], 0);
        }
        if (wp < 0 || !wp_line(wp, &p)) continue;
        idx[n] = i;
        grid[n] = g;
        lat[n] = point_lat(&p, pos);
        dry[n] = p.dry;
        lo[n] = p.width_l > 0.5f ? -p.width_l : -1.0e6f;
        hi[n] = p.width_r > 0.5f ? p.width_r : 1.0e6f;
        n++;
    }
    /* Grid order. */
    for (i = 1; i < n; i++) {
        for (j = i; j > 0 && grid[j] < grid[j - 1]; j--) {
            int ti = idx[j], tg = grid[j];
            float tl = lat[j], tlo = lo[j], thi = hi[j], td = dry[j];
            idx[j] = idx[j - 1]; grid[j] = grid[j - 1]; lat[j] = lat[j - 1]; lo[j] = lo[j - 1]; hi[j] = hi[j - 1]; dry[j] = dry[j - 1];
            idx[j - 1] = ti; grid[j - 1] = tg; lat[j - 1] = tl; lo[j - 1] = tlo; hi[j - 1] = thi; dry[j - 1] = td;
        }
    }
    i = 0;
    while (i < n) {
        int row = (grid[i] - 1) / 2, end = i, k;
        while (end < n && (grid[end] - 1) / 2 == row) end++;
        for (k = i; k < end; k++) {
            lane[k] = lat[k];
            if (row > 0 && nref > 0) {
                float wlo = lat[k] - 3.0f, whi = lat[k] + 3.0f, ref = refs[0], first, second;
                if (wlo < lo[k]) wlo = lo[k];
                if (whi > hi[k]) whi = hi[k];
                if (nref > 1 && fabsf(refs[1] - lat[k]) < fabsf(refs[0] - lat[k])) ref = refs[1];
                first = (game_rand() & 1) ? ref - 2.0f : ref + 2.0f;
                second = 2.0f * ref - first;
                if (first >= wlo && first <= whi) lane[k] = first;
                else if (second >= wlo && second <= whi) lane[k] = second;
            }
        }
        nref = 0;
        for (k = i; k < end && nref < 2; k++) refs[nref++] = lane[k];
        i = end;
    }
    for (i = 0; i < n; i++) {
        Bot *b;
        if (idx[i] < 0) continue;
        b = &g_bot[idx[i]];
        b->line = 8;
        b->lat = lat[i];
        b->lat_e = lat[i] - dry[i];
        b->lat_set = 1;
        b->start_off = lane[i] - dry[i];
        b->start_run = 0;
        /* No line change for 0..9.98 s after the green. */
        b->line_lock = clock + (float)(game_rand() % 500) * 0.02f;
    }
}

/* One step of the blips' throttle (the table of 26 values at 0x734018): sin(0.05 k) to four decimals. */
static float blip_step(int k) {
    return rintf(sim_sinf(0.05f * (float)k) * 10000.0f) / 10000.0f;
}

/* A car waiting in a race's lights' phase (the controller's phase 4, sub_430FC0; spec_drapeaux 3.6), from the phase's
   start (the lights' launch, 3 s before the first light: sub_4844A0, sub_484560): brake 1 and the wheel straight as in
   any wait, neutral asked at every tick (sub_5952D0 with 0, grid_rev), and the throttle:
   - while the time since the first light (the steward's flt_9D4BE8, so negative before it) is at most
     2.5 + 2 x (1/7) x (the car's index in the list of vehicles mod 8) s (+0x3EF8: the player's car 0, the field from 1 in
     the order the cars were added: Bot.slot), blips: at the end of a part (a placing's 0 at once) the next one begins,
     press and rest in turn, the tick of the change at 0; a press lasts (rand() % 100) x 0.01 s and reads the table
     rising, step floor(25 d) with d the time since the part began held to [0, 1]; a rest lasts 1 + (rand() % 100) x 0.02 s
     and reads it from its top down, step 25 - floor(25 d), then 0;
   - after that the revs held: 0.5 + 0.004 x ((launch speed +0x3174 + stored limit +0x317C) / 2 - the engine's speed
     +0x3178), speeds in rad/s, held to [0, 1].
   The real game's race 043 (the player's car under the AI, index 0): blips from the lights' launch (1.55 s) to 2.5 s
   after the first light, each rest from 0.949, then 14,614 rpm held at a throttle of 0.270, the middle of its launch
   speed (9,516.8 rpm) and its limit (18,615) less 57.4 rad/s. Until 27 November 2026 the port blipped from the first
   light only, by the grid slot, each rest from the press's height, and held the middle of the idle and RevLimitLogic in
   rpm: the throttle at 0 and the engine at its idle (4,037.5 rpm on the BMW F1 2007), from which the car pulled away at
   its idle's torque, as out of a garage.
   The phase reads the session's double (sub_430FC0, at 53 bits): the window, kept in the register, against the double
   less the first light's float; the part's end compared with the double, its start the double's float, the time into
   the part the double less that start stored as a float; a part's end the float of the double (stored across the
   rand() call) plus its length. Until 27 November 2026 the AI's float copy of the clock. */
static float grid_throttle(Bot *b, double clock) {
    float launch, limit, w, thr;
    if (2.5f + 2.0f * ((1.0f / 7.0f) * (float)(b->slot % 8)) >= clock - g_race.lights_t0) {
        float d;
        int k;
        if (clock >= b->blip_end) {
            b->blip_t0 = clock;
            b->blip_up = !b->blip_up;
            if (b->blip_up) b->blip_end = (float)(game_rand() % 100) * 0.01f + (float)clock;
            else b->blip_end = (float)(game_rand() % 100) * 0.02f + (float)clock + 1.0f;
            return 0;
        }
        d = clock - b->blip_t0;
        if (d < 0) d = 0;
        else if (d > 1.0f) d = 1.0f;
        k = (int)(d * -25.0f);
        return blip_step(b->blip_up ? -k : 25 + k);
    }
    phys_ai_rev_speeds(&launch, &limit, &w);
    thr = (float)((((double)limit + (double)launch) * 0.5 - (double)w) * (double)0.004f + 0.5);
    if (thr < 0) thr = 0;
    else if (thr > 1.0f) thr = 1.0f;
    return thr;
}

static void grid_rev(Bot *b, float dt) {
    PhysInput in;
    /* In the tick: its buffer is the live car (capture saves it, nothing to copy). */
    phys_state_use(b->car);
    pull_car(b);
    /* Neutral at once (sub_5952D0 with 0, at every tick of the phase). */
    phys_ai_neutral();
    memset(&in, 0, sizeof(in));
    in.brake = 1.0f;
    in.select_gear = 0;
    in.throttle = grid_throttle(b, g_clock_s);
    wait_pedals(b, &in.throttle, &in.brake);
    b->brake = in.brake;
    /* The pedals sent (the sound's throttle, the telemetry's brake), the car stepped here. */
    b->thr_out = in.throttle;
    b->cmd = in;
    phys_set_pass_front(b->front_z);
    phys_step_ai(&in, dt, spin_passes());
    pull_car(b);
    capture(b);
}

/* Track heading at a waypoint, in the yaw convention (nose = (-sin, -cos)). */
static float track_heading(const TrackPoint *p) {
    TrackPoint n;
    if (p->next < 0 || !wp_line(p->next, &n)) return 0;
    return sim_atan2f(-(n.x - p->x), -(n.z - p->z));
}

/* Target of the spin brake and of the reverse (modes 0 and 1, spec_erreurs 3.5): the nearer road edge, counted from the
   line point E (wl' = width_l - 1.5 + lp, wr' = width_r - 1.5 - lp): on its side, half way between the collision width
   (wp_dwidth) less 1.5 m and that edge, held to the road outside qualifying. Without wp_dwidth, the road edge. */
static float nearest_edge(int w, const TrackPoint *p, float lat) {
    float wl = p->width_l > 0.5f ? p->width_l : 5.0f;
    float wr = p->width_r > 0.5f ? p->width_r : 5.0f;
    float lp = p->dry, wlp = wl - 1.5f + lp, wrp = wr - 1.5f - lp, le = lat - lp, t;
    if (!g_aw_ok || w < 0 || w >= g_aw_n || !(g_aw_dl[w] > 0.5f) || !(g_aw_dr[w] > 0.5f))
        return fabsf(lat - wr) + 1.0f <= fabsf(lat + wl) ? wr : -wl;
    if (fabsf(le - wrp) + 1.0f <= fabsf(le + wlp)) t = 0.5f * ((g_aw_dr[w] - 1.5f) + wrp);
    else t = -0.5f * ((g_aw_dl[w] - 1.5f) + wlp);
    if (!g_race.qualifying) {
        if (t > wrp) t = wrp;
        if (t < -wlp) t = -wlp;
    }
    return lp + t;
}

/* After a spin or a stop the car rejoins on the edge line nearest it (inside - 3.5 m or
   outside + 3.5 m), off the racing line, and keeps it at least 5 s. */
static void realign(Bot *b, float clock) {
    TrackPoint p;
    b->rec = REC_NONE;
    b->rec_guard = clock + 2.0f;
    if (b->retired || b->wp < 0 || !wp_line(b->wp, &p)) return;
    if (g_lines <= 1) {
        b->line = 8;
        b->recovering = 1;
        return;
    }
    /* Mode 2: the nearer edge line, then 2 s before another line change (spec_erreurs 3.5). The game sets it at once;
       the port fades to it (0.005 per tick) so the aimed point does not jump 3.5 m. */
    {
        float lc = car_lat(b, &p);
        line_request(b, fabsf(lc - line_lat(&p, 6)) <= fabsf(lc - line_lat(&p, 10)) ? 6 : 10, 0.005f);
    }
    b->line_until = clock + 2.0f;
    b->recovering = 1;
}

/* Spin and stuck detection, then the recovery steps. Runs before the controls of the step.
   Spin: drift beta past 0.5 rad above 0.5 m/s adds 5 to a counter, otherwise it loses 1; past 50
   the car brakes. Stuck: less than 1 m in 4 s (outside the guard) starts a reverse. */
static void recover_step(Bot *b, float clock) {
    TrackPoint p;
    float beta, head, gw[4], lat;
    int have = b->wp >= 0 && wp_line(b->wp, &p);
    beta = wrap_pi(sim_atan2f(-b->vel[0], -b->vel[2]) - b->yaw);
    /* The game runs the detection and the recovery (sub_42D260, sub_429800, sub_429A30, sub_4296F0) at every tick its
       state machine drives the car (sub_4318C0: a state above 4 and sub_42C020 driving), whatever the state: the pit
       lane, the way out of the garage and of the stall included. Until 20 November 2026 the port ran them on the track
       only (the slide counter alone in the lane): a car pinned against the lane's wall stayed there. */
    if ((b->state != ST_TRACK && b->state != ST_PIT) || b->retired || !have) {
        b->rec = REC_NONE;
        b->slip_n = 0;
        return;
    }
    head = wrap_pi(b->yaw - track_heading(&p));
    lat = car_lat(b, &p);
    phys_wheel_grip(gw);
    if (b->rec == REC_NONE) {
        if (fabsf(beta) > 0.5f && b->speed > 0.5f) b->slip_n += 5.0f;
        else if (b->slip_n > 0) b->slip_n -= 1.0f;
        if (b->slip_n > 50.0f) {
            b->slip_n = 0;
            if (g_lines > 1) b->rec = REC_BRAKE;
        }
    }
    if (b->rec == REC_NONE || b->rec == REC_UNSTICK) {
        if (clock >= b->stuck_next) {
            float dx = b->pos[0] - b->stuck_pos[0], dy = b->pos[1] - b->stuck_pos[1], dz = b->pos[2] - b->stuck_pos[2];
            if (b->rec == REC_UNSTICK) {
                /* The reverse ends at the deadline, whether the car moved or not (sub_429800: 4 s at most), with the
                   guard of 2 s that keeps the same deadline from starting another. Until 22 November 2026 a car that
                   had not moved 1 m in reverse went on reversing. */
                b->rec = g_lines > 1 ? REC_STOP : REC_NONE;
                b->rec_guard = clock + 2.0f;
            } else if (b->stuck_next > 0 && dx * dx + dy * dy + dz * dz < 1.0f && clock > b->rec_guard) {
                b->rec = REC_UNSTICK;
                b->slip_n = 0;
            }
            memcpy(b->stuck_pos, b->pos, sizeof(b->stuck_pos));
            b->stuck_next = clock + 4.0f;
        }
    }
    switch (b->rec) {
    case REC_BRAKE:
        b->rec_lat = nearest_edge(b->wp, &p, lat);
        if (b->speed < 4.0f || (gw[2] > 0.9f && gw[3] > 0.9f)) {
            if (fabsf(beta) <= 1.5f) realign(b, clock);
            else if (fabsf(head) > 1.5f) {
                b->rec_guard = clock + 3.0f;
                b->rec = REC_BACK;
            } else if (b->speed < 0.2f) {
                realign(b, clock);
            }
        }
        break;
    case REC_BACK: {
        /* The step's flag "on the track" (0x5978, sub_429A30 at its mode 1 test); until 19 November 2026 (evening) the
           road widths + 2.5 m around the car's origin. */
        int on_road = b->on_track;
        int sliding = b->speed >= 4.0f && (gw[2] <= 0.9f || gw[3] <= 0.9f);
        b->rec_lat = nearest_edge(b->wp, &p, lat);
        if (fabsf(head) < 0.5f) b->rec = REC_BRAKE;
        else if (!(clock <= b->rec_guard && ((fabsf(lat - b->rec_lat) >= 1.5f && on_road) || sliding))) b->rec = REC_STOP;
        break;
    }
    case REC_UNSTICK: {
        float bear = sim_atan2f(-(p.x - b->pos[0]), -(p.z - b->pos[2]));
        b->rec_lat = 0;
        if (fabsf(wrap_pi(bear - b->yaw)) < 0.5f) {
            b->rec = g_lines > 1 ? REC_STOP : REC_NONE;
            b->rec_guard = clock + 2.0f;
        }
        break;
    }
    case REC_STOP:
        b->rec_lat = 0;
        if (b->speed < 0.2f) realign(b, clock);
        break;
    default:
        break;
    }
}

/* Retirement, at the 5 s checks (spec_stands 3.6, sub_42B5B0 as a landmark): mechanical state 2 (a failure that
   puts the car out: engine, brakes, suspension, a wheel torn off), the fuel gone, or fewer than four wheels (the port
   also keeps its broken engine). The car aims 5 m past the nearer road edge (or keeps going if already that far out)
   and brakes once inside the last quarter metre of the road. Stopped off the road, it is put in its garage; the safety
   car, which the game's checks do not leave out, stays there (ai_tick). Before 15 November the fuel and the engine
   were tested at every step and the mechanical state not at all: a car whose brakes or suspension had failed drove
   on. The checks run for every driving state above 4 (sub_4318C0 calls sub_4316E0, then sub_42B5B0, for them all): on
   the track and in the pit lane alike, the ways out of the garage and of the stall included (the port's ST_PIT). So a
   car that Vehicle Removal put out of use in the lane (stuck there 30 s, sub_5A0DA0) retires at its next check and,
   outside a race, is put in its garage. Until 26 November 2026 the port checked a car on the track only: such a car
   stayed in the lane for the rest of the session, the file behind it with it. */
static int retire_state(const Bot *b) {
    return b->state == ST_TRACK || b->state == ST_PIT;
}

static void retire_check(Bot *b, float clock) {
    /* A retiring car in a race: its engine is cut again at each of its 5 s checks (sub_42B5B0, sub_595500; the physics
       call applies it, spec_ai_physics 12). */
    if (b->retired == 1 && g_race.race && retire_state(b) && clock >= b->check_next) {
        b->check_next = clock + 5.0f;
        b->engine_cut = 1;
    }
    if (b->retired || !retire_state(b) || b->finished) return;
    if (clock >= b->check_next) {
        int wing;
        float susp;
        b->check_next = clock + 5.0f;
        if (phys_ai_mech(0) == 2 || b->fuel <= 0.001f || phys_engine_dead() || phys_damage_state(&wing, &susp) > 0) {
            b->retired = 1;
            if (g_race.race) b->engine_cut = 1;
        }
        /* Has to pit with its gearbox stuck, more than two laps from the end: it asks for the pits now (the same checks,
           sub_42B5B0 as a landmark), where its race ends (begin_stop); the request is ignored in the lane (spec_stands
           3.7). */
        else if (b->state == ST_TRACK && g_race.race && phys_ai_mech(0) == 1 && phys_ai_box_stuck() && b->laps + 2 < session_laps() && !b->want_pit && !b->to_box &&
                 !(g_yel.pits_closed || g_yel.state == 2))
            b->want_pit = 1;
    }
    if (b->retired) {
        /* The reason the monitor shows (spec_commissaire 2.1): the game keeps the first failure it saw (the car's own,
           spec_annexes_physique 2.12: engine 1, gearbox 2, suspension 4, brakes 5, a wheel torn off 6), then the dry
           tank. */
        b->dnf_why = phys_dnf_reason() ? phys_dnf_reason() : b->wheels_off > 0 ? 6 : b->fuel <= 0.001f ? 9 : 0;
        b->rec = REC_NONE;
    }
}

static void retire_aim(Bot *b) {
    TrackPoint p;
    float lat, wl, wr;
    if (b->wp < 0 || !wp_line(b->wp, &p)) return;
    lat = car_lat(b, &p);
    /* (sub_42B5B0 reads the step's latitude 0x5744 at 0x42B728.) */
    wl = p.width_l > 0.5f ? p.width_l : 5.0f;
    wr = p.width_r > 0.5f ? p.width_r : 5.0f;
    if (lat < -wl - 5.0f) b->rec_lat = lat - 0.5f;
    else if (lat > wr + 5.0f) b->rec_lat = lat + 0.5f;
    else b->rec_lat = fabsf(lat + wl + 5.0f) <= fabsf(lat - wr - 5.0f) ? -wl - 5.0f : wr + 5.0f;
}

static int retire_braking(const Bot *b) {
    TrackPoint p;
    float lat;
    if (b->wp < 0 || !wp_line(b->wp, &p)) return 1;
    lat = car_lat(b, &p);
    return lat < -((p.width_l > 0.5f ? p.width_l : 5.0f) - 0.25f) || lat > (p.width_r > 0.5f ? p.width_r : 5.0f) - 0.25f;
}

/* Who warns the cars behind: a car rejoining until healthy (whatever its place), and, only while it is on the track
   (0x5978), a car in a recovery step, a retiring car, or an ordinary car on the main path well under its line speed for a
   while or pointing off the track (sub_425CC0: the flag tested at 0x426C16 before the lane's mark and this one, branch 0
   at 0x426CE0, the mark at 0x426D64; sub_42D260, sub_4296F0, sub_429A30, sub_42B5B0: the flag before each mark). Until
   19 November 2026 the port posted the ordinary car's mark wherever the car was: a car crawling in the pit lane beside
   Montreal's main straight, its waypoint on the main path 11 m away, marked the straight at 1 m/s and every car on it
   braked to 20 m/s; the recovering and retiring cars checked the road's edge itself, 1 m inside the game's.
   The flag is the step's own (0x5978, step_lat: the latitude of the car's point R at a new waypoint, held between), not
   one measured again from the car's origin at each tick (until 19 November 2026, evening). The ordinary car's mark is the
   waypoint step's (step = 1: every car before every controller, step_marks), the others the tick's (sub_42D260 and the
   recovery and retirement steps it calls: step = 0, in the car's controller, before its passes); until 19 November 2026
   (evening) all were posted after the car's passes, at the end of its tick. */
static float warn_ref(Bot *b) {
    AiVeh *const AV = veh_sel(b);
    return b->rec_target > 1.0f ? b->rec_target : ((b->wp < AV->lim_n && AV->lim) ? AV->lim[b->wp] * (b->pace_now > 0 ? b->pace_now : 1.0f) : AV->top);
}

static void warn_behind(Bot *b, int self, float clock, int step) {
    TrackPoint p;
    float vref, head;
    if (b->state != ST_TRACK || b->wp < 0 || !wp_line(b->wp, &p)) return;
    vref = warn_ref(b);
    if (step) {
        if (b->speed > 0.8f * vref || b->speed > 40.0f) b->ok_t = clock;
        head = fabsf(wrap_pi(b->yaw - track_heading(&p)));
        if (b->rec == REC_NONE && !b->retired && b->on_track && p.branch == 0 && (clock - b->ok_t > 1.0f || head > 0.7f) &&
            vref - 5.0f > b->speed)
            post_mark(b, self);
        return;
    }
    if (b->recovering && ((clock - b->ok_t < 0.5f && b->speed > 0.75f * vref) || b->speed > 50.0f)) b->recovering = 0;
    if (b->recovering || b->rec == REC_STOP ||
        ((b->rec == REC_BRAKE || b->rec == REC_BACK || b->rec == REC_UNSTICK || b->retired == 1) && b->on_track && b->speed < vref))
        post_mark(b, self);
}

/* The lane's braking mark (the end of sub_425CC0, at every car's waypoint step): a car driving (not waiting, not stopped,
   not at rest in its garage) whose current waypoint is on branch 1, on the track there (0x5978: the widths + 1 m; the
   port took the widths + 2.5 m until 19 November 2026), braking harder than 5 m/s2 (0.2 (|v + a 1 s| - |v|) under -1)
   and faster than the formation's speed Vf (FormationSpeedKPH, flt_9D4B70; strictly) marks its own waypoint full width at its speed for 0.25 s (sub_4325A0):
   the cars behind it on the pit branch see in their braking walk that it brakes. The safety car is left out as for the
   other marks of the port. */
static void lane_brake_mark(const Bot *b, int self) {
    TrackPoint p;
    float vf = g_yel.vf > 1.0f ? g_yel.vf : game_kph_ms(80.0f);
    if (b->state == ST_GRID || b->state == ST_GARAGE || b->state == ST_STOP || b->wp < 0 || !wp_line(b->wp, &p) || p.branch != 1)
        return;
    if (!(b->acc_trend < -1.0f) || !(b->speed > vf)) return;
    if (!b->on_track) return;
    post_full(b, self, 0.25f);
    if (g_lane_log) {
        char d[48];
        snprintf(d, sizeof(d), "acc=%.2f vf=%.1f", b->acc_trend, vf);
        lane_note(b, "mark", d);
    }
}

/* The waypoint step of every car before any controller (sub_4625A0: sub_425CC0 for every car, then sub_4318C0 for every
   car): its latitude and its flag "on the track" (step_lat), then the marks of its step, the lane's braking mark and the
   slow car's (sub_425CC0 at 0x426C16 to 0x426D64), from the car as its last passes left it (the waypoint passed after
   them, ai_tick's end). Every controller of the tick then reads the same latitudes and marks, whatever its place in the
   order. Until 19 November 2026 (evening) the port measured the latitude in the car's own tick and posted these marks at
   the end of it, after its passes: the cars before it met them a tick later than the game's. */
static void step_marks(float clock, float dt) {
    AiVeh *av0 = AV;
    PerfT *pt0 = PT;
    int i;
    if (!(dt > 0) || !g_hold) return;
    for (i = -2; i < g_count; i++) {
        int is_sc = i == -2, is_pl = i == -1;
        Bot *b = is_sc ? sc_bot() : is_pl ? &g_bot[PL_ID] : &g_bot[i];
        if (is_sc && (!g_lead.shown || !b->car)) continue;
        if (is_pl && !g_pl_ai) continue;
        if (!b->car || b->state == ST_GRID || b->state == ST_GARAGE || b->state == ST_STOP) continue;
        rho_step(b);
        step_lat(b);
        if (is_sc) continue;
        warn_behind(b, is_pl ? PL_ID : i, clock, 1);
        lane_brake_mark(b, is_pl ? PL_ID : i);
    }
    AV = av0;
    PT = pt0;
}

/* "lanelog" (lane_note): the car's step on the pit branch going in, the wp_wpse point passed, and its new contact records
   in the lane with the nearest other car (the player, the field). Reads only. */
static void lane_journal(Bot *b, const float *player, float player_speed) {
    TrackPoint p, q;
    char d[200];
    int br = (b->wp >= 0 && wp_line(b->wp, &p)) ? p.branch : 0, in = b->state == ST_PIT && !b->outbound;
    if (in && br != 0 && b->jl_br == 0) {
        b->jl_vmax = b->speed;
        lane_note(b, "enter", "");
    }
    if (in && br != 0 && b->speed > b->jl_vmax) b->jl_vmax = b->speed;
    if (b->wp != b->jl_wp && b->jl_wp >= 0 && wp_line(b->jl_wp, &q) && q.wpse && br != 0) {
        snprintf(d, sizeof(d), "vmax=%.1f", b->jl_vmax);
        lane_note(b, "wpse", d);
    }
    if (b->crec > b->jl_crec && (b->state == ST_PIT || b->state == ST_STOP || br != 0)) {
        float hx, hz, best = 1.0e9f, gd = 0, cl = 0, sd = 0;
        int j, who = -9, ost = -1, ole = 0;
        heading_fwd(b->yaw, &hx, &hz);
        for (j = -1; j < g_count; j++) {
            const float *pos, *vel;
            float dx, dz, d2;
            if (j >= 0 && (&g_bot[j] == b || !g_bot[j].car || g_bot[j].state == ST_GARAGE)) continue;
            if (j < 0 && !player) continue;
            pos = j < 0 ? player : g_bot[j].pos;
            vel = j < 0 ? g_player_rival.vel : g_bot[j].vel;
            dx = pos[0] - b->pos[0];
            dz = pos[2] - b->pos[2];
            d2 = dx * dx + dz * dz;
            if (d2 < best) {
                best = d2;
                who = j;
                gd = dx * hx + dz * hz;
                sd = dx * hz - dz * hx;
                cl = (b->vel[0] - vel[0]) * hx + (b->vel[2] - vel[2]) * hz;
                if (gd < 0) cl = -cl;
                ost = j < 0 ? -1 : g_bot[j].state;
                ole = j < 0 ? 0 : g_bot[j].lane_entry;
            }
        }
        snprintf(d, sizeof(d), "rec=%d other=%d ost=%d ole=%d dist=%.1f gap=%.1f side=%.1f close=%.1f pv=%.1f br=%d", b->crec - b->jl_crec,
                 who, ost, ole, sqrtf(best), gd, sd, cl, player_speed, br);
        lane_note(b, "contact", d);
    }
    if (!in && b->state != ST_STOP) b->jl_vmax = 0;
    b->jl_br = in ? br : 0;
    b->jl_wp = b->wp;
    b->jl_crec = b->crec;
}

/* The car its stall is taken by (an AI index, PL_ID the player's car; -1 the stall is free) and that car's stop state:
   the rule of hold_for_stall, read without acting (crew_track reads it too). */
static int stall_taken_by(const Bot *b, int *state) {
    StallMate sm;
    float d3[3], my2;
    int j, self = (int)(b - g_bot);
    for (j = 0; j < 3; j++) d3[j] = (b->car ? b->cgw[j] : b->pos[j]) - b->stall[j];
    my2 = d3[0] * d3[0] + d3[1] * d3[1] + d3[2] * d3[2];
    for (j = -1; j < g_count; j++) {
        if (!stall_mate(b, j, &sm)) continue;
        if (sm.stop == 3 || sm.at_stall || sm.leaving || (sm.stop == 2 && (sm.d2 < my2 || (sm.d2 == my2 && sm.who < self)))) {
            if (state) *state = sm.stop;
            return sm.who;
        }
    }
    return -1;
}

/* ~Shared Stall Waits A Lap (port.h), in the lane: the game's approach ignores a car standing at its own stall
   (sub_430A90: a car within sqrt 3 m of its garage spot or its stall is no neighbour), which for two cars of one pit is
   the deciding car's stall, so the second car of a pit drives into the first. With the choice, a car heading for its
   stall (approach_stall) while another car of its pit is served or waits there, stands on it, is on its way out of it
   (the game's states 10 and 19), or is in the lane for it nearer to it (it gets there first; the nearer of the two
   goes, the lower index at a tie) holds on the lane's line short of its stall, where the approach would start moving
   toward the stall (1.34 K from the mark, spec_garage 3.6): its ceiling A the distance left to that point, the lane's
   single-file law (spec_peloton 4.10: v_o + d' - 7) behind a car standing 7 m past it, then the brake 1 within 0.5 m of
   it (the stop's own test), until the stall is free; then it turns into its stall as usual, and only then calls its
   animated crew (crew_track). The cars behind it in the lane's file stop behind it (pit_file). A car meets this after the
   lap's wait (stall_wait_lap) only when it came in anyway: its fuel short of one more lap, a stop asked without the
   decision (the human player's own, a session's end, a retirement). 1 while it holds. */
static int hold_for_stall(Bot *b, const TrackPoint *lane) {
    char text[240], name[32];
    float dx, dz, s, k, gap;
    int by, st = 0;
    by = stall_taken_by(b, &st);
    if (by < 0) {
        if (b->hold_by > 0) {
            snprintf(text, sizeof(text), "goes on to its stall: free after %.2f s", g_clock - b->hold_t0);
            stall_note(b, text);
            b->hold_by = 0;
        }
        return 0;
    }
    {
        float ref[2];
        bot_ref(b, ref);
        dx = b->stall[0] - ref[0];
        dz = b->stall[2] - ref[1];
    }
    s = point_lat(lane, b->stall);
    k = fabsf(s) + 10.0f;
    if (k > 28.0f) k = 28.0f;
    gap = sqrtf(dx * dx + dz * dz) - 1.34f * k;
    b->stall_hold = 1;
    b->hold_v = gap > 0 ? gap : 0;
    b->force_on = 0;
    b->stall_brake = 0;
    if (b->hold_by != by + 1) {
        snprintf(text, sizeof(text), "holds short of its stall, %.1f m from the point 1.34 K = %.1f m before its mark: %s of its pit (%d) there (state %d)",
                 gap, 1.34f * k, mate_name(by, name, sizeof(name)), b->team, st);
        stall_note(b, text);
        if (b->hold_by == 0) b->hold_t0 = g_clock;
        b->hold_by = by + 1;
    }
    return 1;
}

/* Into the stall (sub_429D50). A stall stub with its link (every pit of the installed AIWs but Brianza_JR's and a few
   of Barcelona_GP, Mills and NAS_BritishGP): with s the stall's latitude off the lane and K = min(|s| + 10, 28):
   from 1.34 K the car moves toward the stall (s -/+ 5, not past the lane line), from K it aims 3 m beyond the stall,
   under 0.5 K at the stall itself. Under 0.5 m from it, or past it, full brake; stopped (under 0.5 m/s) the car is set
   on PitPos/PitOri and served. (The game measures that within -10 to 50 m of the stall along the lane, which its stub's
   stall always is when the car is that close; beyond, the same.) A stall waypoint without a link: below. */
static void approach_stall(Bot *b) {
    TrackPoint lane, nx;
    float s, dx, dz, d, along, k, ldx = 0, ldz = -1, l;
    b->stall_aim0 = 0;
    b->stall_hold = 0;
    if (b->state != ST_PIT || b->outbound || b->stop_wp < 0 || b->to_box || !wp_line(b->stop_wp, &lane)) {
        if (b->exit_phase != 10) b->force_on = 0;
        b->stall_brake = 0;
        b->hold_by = 0;
        return;
    }
    if (approach_on(b) && b->wp >= 0) {
        /* The stall's distance the approach keeps (0x597C, sub_429D50 at 0x42A129 to 0x42A1BB): the stall waypoint's
           lane distance less the car's waypoint's (sub_431E90); within -10 to 50 m, with a link the horizontal
           distance from R to the stall waypoint, without one 100. The port's choice ~AI Turns Into Its Stall (a stall
           without a stub approached as a stub's): the distance from R to PitPos. The walk reads it (walk_in). */
        float D = lane_d(b->stall_g) - lane_d(b->wp);
        if (D > -10.0f && D < 50.0f) {
            TrackPoint g;
            float ref[2], gx = b->stall[0], gz = b->stall[2];
            if (b->stall_lk >= 0 && wp_line(b->stall_g, &g)) {
                gx = g.x;
                gz = g.z;
            }
            bot_ref(b, ref);
            D = b->stall_lk >= 0 || b->stall_turn ? sqrtf((gx - ref[0]) * (gx - ref[0]) + (gz - ref[1]) * (gz - ref[1])) : 100.0f;
        }
        b->stall_d = D;
    }
    if (port_on(PORT_SHARED_STALL_WAITS) && hold_for_stall(b, &lane)) return;
    if (b->stall_lk < 0 && b->stall_g >= 0 && b->wp >= 0 && !b->stall_turn) {
        /* A stall waypoint without a link (no stall stub: Brianza_JR), sub_429D50 [H]: its distance D along the lane
           less the car's waypoint's (sub_431E90). Within -10 to 50 m the game takes D as 100 m (the straight distance
           to the waypoint as the "projection", always positive): no imposed latitude, no stop, and the walk has no
           point with the curvature 0.8; from 50 m on, nothing either. At 10 m past it (D <= -10): throttle 0, brake 1,
           the stall waypoint's own latitude (its wp_path, the lane's line) and the aim on the current waypoint; once
           under 0.5 m/s the car is put on PitPos / PitOri and served. So the car drives past its stall at the lane's
           speed, brakes once its waypoint is 10 m beyond the stall's, and is set back on its stall at rest: what the
           real game's recordings 035, 037 and 039 show (the BMW at Brianza_JR stopped 15 m past its stall, the
           Hammer 44 m, both set on PitPos in the same 1/40 s). The game reads no session here (sub_429D50, sub_431E90:
           a race's approach is a practice's). Until 23 November 2026 the port dived into the box from PitPos as for a
           stub: that approach is kept as the port's choice ~AI Turns Into Its Stall (port.h, 1 by default: the car turns
           into its box and stops on it, below; 0 this rule of the game). */
        float D = lane_d(b->stall_g) - lane_d(b->wp);
        TrackPoint g;
        if (D > -10.0f) {
            b->force_on = 0;
            b->stall_brake = 0;
            return;
        }
        b->stall_brake = 1;
        if (b->speed < 0.5f) {
            b->force_on = 0;
            b->stall_brake = 0;
            begin_stop(b);
            return;
        }
        b->force_on = 1;
        b->force_lat = wp_line(b->stall_g, &g) ? g.path0 : 0;
        b->stall_aim0 = 1;
        return;
    }
    s = point_lat(&lane, b->stall);
    {
        float ref[2];
        bot_ref(b, ref);
        dx = b->stall[0] - ref[0];
        dz = b->stall[2] - ref[1];
    }
    d = sqrtf(dx * dx + dz * dz);
    if (lane.next >= 0 && wp_line(lane.next, &nx)) {
        ldx = nx.x - lane.x;
        ldz = nx.z - lane.z;
        l = sqrtf(ldx * ldx + ldz * ldz);
        if (l > 1.0e-3f) { ldx /= l; ldz /= l; }
    }
    along = dx * ldx + dz * ldz;
    k = fabsf(s) + 10.0f;
    if (k > 28.0f) k = 28.0f;
    if (d >= 1.34f * k) {
        b->force_on = 0;
    } else {
        b->force_on = 1;
        if (d >= k) b->force_lat = s > 0 ? sim_fmaxf(s - 5.0f, 0) : sim_fminf(s + 5.0f, 0);
        else if (d >= 0.5f * k) b->force_lat = s > 0 ? s + 3.0f : s - 3.0f;
        else {
            /* Within half K: the stall's latitude, and the aim on the current waypoint (its fraction kept): the walk
               sets the slot to 0 after the aim's own slot (sub_429D50 at 0x42A32F, spec_garage 3.6; read by the bounds,
               the lateral law and the steering of this tick). Until 19 November 2026 the port kept the aim's slot. */
            b->force_lat = s;
            b->stall_aim0 = 1;
        }
    }
    if (d < 0.5f || along < 0) b->stall_brake = 1;
    if (b->stall_brake && b->speed < 0.5f) {
        b->force_on = 0;
        b->stall_brake = 0;
        begin_stop(b);
    }
}

/* Drafting (spec_annexes_physique 4.1, spec_aero_joueur 10): every car on the track (the player, the safety car, the
   field out of its garage) leaves a wake along its arc and samples the others'. X is the CG (the car's origin plus its
   vehicle's CG turned with it). The player's samples go to its physics now (the live car is the player's); each AI car
   keeps the mean of its two for its ticks. */
static void to_world_ai(const float rot[9], const float l[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
}

/* g7: the player's wake mean, kept for the cockpit's vibration (spec_retros_cockpit 6). */
static float g_player_wake[3];

static void draft_update(void) {
    PhysWakeCar w[g_count + 2];
    Bot *who[g_count + 2];
    int n = 0, i, k;
    if (g_player_on && g_hold && !g_pl_ai) {
        memset(&w[n], 0, sizeof(w[n]));
        /* The player's point for the wakes: its whole CG aimed at by the placement (sub_593310, physics.c). */
        phys_draft_point(w[n].cg);
        for (k = 0; k < 3; k++) {
            w[n].z[k] = g_player_rival.rot[6 + k];
            w[n].vel[k] = g_player_rival.vel[k];
        }
        phys_accel(w[n].acc);
        w[n].def = 0;
        who[n++] = 0;
    }
    for (i = -2; i < g_count; i++) {
        Bot *b = i == -2 ? sc_bot() : i == -1 ? &g_bot[PL_ID] : &g_bot[i];
        float cg[3];
        if (i == -2 && !g_lead.shown) continue;
        if (i == -1 && !g_pl_ai) continue;
        if (!b->car || b->state == ST_GARAGE) continue;
        memset(&w[n], 0, sizeof(w[n]));
        to_world_ai(b->rot, veh_of(b)->cg, cg);
        for (k = 0; k < 3; k++) {
            w[n].cg[k] = b->pos[k] + cg[k];
            w[n].z[k] = b->rot[6 + k];
            w[n].vel[k] = b->vel[k];
            w[n].acc[k] = b->acc[k];
        }
        w[n].def = phys_state_def(b->car);
        who[n++] = b;
    }
    /* The player's car not among them (at the monitor, parked in its garage; or driven by the AI, which keeps its own in
       its bot): no wake of its own counted here, its mean is 0 (the game samples every vehicle, the parked one in its
       garage out of every wake: sub_45FA80). Until 18 November 2026 it kept its last value at the monitor. */
    if (!(g_player_on && g_hold && !g_pl_ai)) memset(g_player_wake, 0, sizeof(g_player_wake));
    if (n < 2) {
        for (i = 0; i < n; i++) memset(w[i].wake, 0, sizeof(w[i].wake));
    } else {
        phys_wake(w, n);
    }
    for (i = 0; i < n; i++) {
        if (!who[i]) {
            phys_set_wake(w[i].wake[0], w[i].wake[1]);
            for (k = 0; k < 3; k++) g_player_wake[k] = 0.5f * (w[i].wake[0][k] + w[i].wake[1][k]);
        } else
            for (k = 0; k < 3; k++) who[i]->wake[k] = 0.5f * (w[i].wake[0][k] + w[i].wake[1][k]);
    }
}

/* g7: the mean of a car's two wake samples (world, m/s; spec_aero_joueur 10.4), index -1 the player's; read by the
   cockpit's vibration (spec_retros_cockpit 6) while the steps do not run. */
void ai_wake_mean(int index, float out[3]) {
    /* The player's car driven by the AI: its bot's, the wake it meets now (the vehicle's own field, sub_595F60). */
    if (index < 0 && g_pl_ai && g_bot[PL_ID].car) memcpy(out, g_bot[PL_ID].wake, sizeof(g_bot[PL_ID].wake));
    else if (index < 0) memcpy(out, g_player_wake, sizeof(g_player_wake));
    else if (index < g_count) memcpy(out, g_bot[index].wake, sizeof(g_bot[index].wake));
    else out[0] = out[1] = out[2] = 0.0f;
}

/* The "prof ai:" line (port tool): the tick's parts beyond those of the "prof:" line (us since the last line), the
   ticks and the cars stepped, the state copies (phys_state_load / save of every kind) and the AI collision passes. */
enum { AIP_PRE, AIP_SETUP, AIP_POST, AIP_END, AIP_N };
static uint64_t g_aip[AIP_N];
static unsigned g_aip_ticks, g_aip_cars;

/* ---- Stage E: the AI cars' passes ahead, on the steps' workers (port; PORTING "Simulation spread over several
   threads") ----
   A car's physics in the tick is its passes, then its collision pass, which meets the cars stepped before it, and what
   follows (reactions, effects, triggers, the line). Its passes read only its own state, its commands of the tick, its
   wake (drafting, before the controllers) and the track: nothing a car stepped before it changes, except an impulse
   that car's contact owes it (pend_on), applied before its passes. Its state and commands are final once its own
   controller is done (no other controller touches them), and no controller reads what the passes write (a copy of the
   state, the car's own AiAhead). So each car's passes start on a worker as soon as its controller is done
   (sim_work_push: the n-th car of the tick on worker n modulo the workers), while the next controllers run on the
   steps' thread; the physics loop waits for them (sim_work_drain), then the cars step in their order as before, each
   taking its passes done ahead (phys_step_ai_after) unless an impulse came in meanwhile: that car's call runs whole,
   as before. A car that is not an AI body is not run ahead. The result is the serial one to the bit, whatever the
   workers and their timing. */
typedef struct AiAhead {
    void *buf;          /* the car's state after its passes (phys_state_bytes) */
    PhysAiAhead r;
    int passes;
    int on;             /* run ahead in this tick */
} AiAhead;
/* One per bot (g_cap + 2, bots_room), the state copies made at their first use and kept. */
static AiAhead g_ahead0[2];
static AiAhead *g_ahead = g_ahead0;
static int g_ahead_n;
static float g_ahead_dt;
static unsigned g_ahead_runs, g_ahead_cars, g_ahead_redone;

/* The tables of a field of cap AI cars (ai_start; spec_nombre_adversaires, PORTING "Number of opponents"): the bots
   with their opponent tables (one entry per AI index and the player's, PL_ID) and the passes run ahead, made again only
   when the capacity changes (the console's ~Max Opponents keeps the 12 of before, in the same blocks). The cars of
   the last field are already freed (ai_reset); every bot is left empty. */
static void bots_room(int cap) {
    int i, n;
    if (cap < 0) cap = 0;
    /* The <scene>.ini tables of the last field go with it (bot_make reads them again). */
    for (i = 0; i < g_cap + 2; i++) {
        free(g_bot[i].lt_lat);
        free(g_bot[i].lt_spd);
        g_bot[i].lt_lat = g_bot[i].lt_spd = 0;
    }
    if (cap != g_cap) {
        for (i = 0; i < g_cap + 2; i++) free(g_ahead[i].buf);
        if (g_bot != g_bot0) {
            free(g_bot);
            free(g_opp);
            free(g_ahead);
        }
        if (cap == 0) {
            g_bot = g_bot0;
            g_opp = g_opp0;
            g_ahead = g_ahead0;
        } else {
            g_bot = xmalloc(sizeof(Bot) * (size_t)(cap + 2));
            g_opp = xmalloc(sizeof(Opp) * (size_t)(cap + 2) * (size_t)(cap + 1));
            g_ahead = xmalloc(sizeof(AiAhead) * (size_t)(cap + 2));
        }
        memset(g_ahead, 0, sizeof(AiAhead) * (size_t)(cap + 2));
        g_cap = cap;
    }
    n = g_cap + 2;
    memset(g_bot, 0, sizeof(Bot) * (size_t)n);
    memset(g_opp, 0, sizeof(Opp) * (size_t)n * (size_t)(g_cap + 1));
    for (i = 0; i < n; i++) g_bot[i].opp = g_opp + (size_t)i * (size_t)(g_cap + 1);
    g_ro_head = -1;
    g_ro_n = 0;
    /* The player's expected speed starts at 0 with his car's AI (sub_4304B0: +0x5AAC), and the last instant he was over
       0.8 of it (+0x57E4) at 0 too. Until 27 November 2026 that instant was kept from the session before. */
    g_pl_ep = 0;
    g_pl_tok = 0;
}

/* The passes of a call of dt: N for the game's tick of 1/40 s (sub_5A1290: N = AIMinPassesPerTick passes of 1/(40 N) s, one
   more past AIRotationThreshold), at least N, in proportion for another dt. The tick's count dt x 40 is rounded to a float
   first: 0.025f x 40 is 1 + 1.5e-8, which is 1 in float but which the PC's evaluation in double (AI_EVAL_DOUBLE) kept, so
   that from 21 November 2026 its AI took N + 1 passes at every tick (4 for 3 at Montreal's BMW), the Vita N. */
static int ai_call_passes_of(float dt, int n) {
    int passes = (int)ceilf((float)(dt * 40.0f) * (float)n);
    return passes > n ? passes : n;
}

/* The passes of a call (as the physics loop counts them, spin_passes): AIMinPassesPerTick, one more past
   AIRotationThreshold, from the car's state before its step. */
static int ahead_passes(const Bot *b, float dt) {
    const AiVeh *v = veh_of(b);
    float r[3], w;
    int n = v->passes > 0 ? v->passes : 1, passes;
    phys_state_local_spin(b->car, r);
    w = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (v->spin > 0 && w > v->spin) n += 1;
    passes = ai_call_passes_of(dt, n);
    return passes > n ? passes : n;
}

/* A car's passes on a worker (sim_work_push): reads its state, commands and wake, writes its own AiAhead only. */
static void ahead_item(void *arg, int k, int lane) {
    Bot *b = k == SC_I ? sc_bot() : &g_bot[k];
    AiAhead *a = &g_ahead[k];
    (void)arg;
    (void)lane;
    memcpy(a->buf, b->car, (size_t)g_bytes);
    a->on = phys_ai_ahead(a->buf, &b->cmd, g_ahead_dt, a->passes, b->wake, track_surface_mt, track_ground_mt, &a->r);
}

/* The start of a tick: nothing run ahead yet; the workers woken now, so that they are up by the first car's passes. */
static void ahead_begin(float dt) {
    int i;
    for (i = 0; i < g_cap + 2; i++) g_ahead[i].on = 0;
    g_ahead_n = 0;
    g_ahead_dt = dt;
    if (dt > 0 && (g_count > 0 || g_pl_ai) && g_hold && sim_workers() > 0) sim_work_open();
}

/* A car's controller is done (cmd_on, its state saved): its passes start on a worker. Nothing when the steps have no
   worker: the tick runs as it always did. */
static void ahead_push(Bot *b, int is_sc) {
    int k = is_sc ? SC_I : (int)(b - g_bot);
    if (sim_workers() <= 0 || !(g_ahead_dt > 0) || !g_bytes || !b->car || b->pend_on) return;
    if (!g_ahead[k].buf) g_ahead[k].buf = xmalloc((size_t)g_bytes);
    g_ahead[k].passes = ahead_passes(b, g_ahead_dt);
    sim_work_push(g_ahead_n++, ahead_item, 0, k);
}

/* Before the physics loop: every car's passes done, the workers back to sleep. */
static void ahead_end(void) {
    sim_work_drain();
    if (g_ahead_n) g_ahead_runs++;
}

/* At the start of a tick (the workers' cycle open): every car that may walk has its walk given out. */
static void walk_ahead_begin(float dt) {
    int i;
    if (g_walk_room < g_cap + 2) {
        WalkJob **n = xmalloc(sizeof(WalkJob *) * (size_t)(g_cap + 2));
        memset(n, 0, sizeof(WalkJob *) * (size_t)(g_cap + 2));
        for (i = 0; i < g_walk_room; i++) n[i] = g_walk_job[i];
        free(g_walk_job);
        g_walk_job = n;
        g_walk_room = g_cap + 2;
    }
    for (i = 0; i < g_walk_room; i++) {
        if (g_walk_job[i]) g_walk_job[i]->on = 0;
    }
    /* None while the AI learns: its controllers write the table the walks read (lrn_step). */
    {
        int mode = (int)port_value(PORT_AI_WALK_AHEAD);
        g_wab_mode = mode > 0 || (mode < 0 && (g_wab.kept < 0 ? (g_wab.block & 1) : g_wab.kept));
        g_wab_t0 = mode < 0 && g_wab.kept < 0 && dt > 0 && sim_workers() > 0 && g_hold && !g_learning ? prof_now() : 0;
    }
    if (!(dt > 0) || sim_workers() <= 0 || !g_hold || g_learning || !g_wab_mode) return;
    for (i = -2; i < g_count; i++) {
        int is_sc = i == -2, is_pl = i == -1, k = is_sc ? SC_I : is_pl ? PL_ID : i;
        Bot *b = is_sc ? sc_bot() : is_pl ? &g_bot[PL_ID] : &g_bot[i];
        WalkJob *j;
        if (!b->car || b->state == ST_STOP || b->state == ST_GRID || b->state == ST_GARAGE || b->remote) continue;
        if (is_sc && !g_lead.shown) continue;
        if (is_pl && !g_pl_ai) continue;
        if (!g_walk_job[k]) g_walk_job[k] = xmalloc(sizeof(WalkJob));
        j = g_walk_job[k];
        {
            /* The inputs as the car will have them at its walk: its controller's aim_prepare comes before (the aimed
               waypoint and the line latitude there, lam_line_e, which the line offsets read; the obstacle mark ended at
               a new waypoint), so it is run here on a copy of the car (it writes only its car, and the current vehicle
               and tables, put back). The copy's own tables would be the pointer of the walk's: the car's are named. A
               controller step before aim_prepare that changes an input (a side timer, a line fade reset) still shows
               in the comparison at the walk, which then walks again: the result stays the serial one to the bit. */
            static Bot ahead_bot;
            AiVeh *av0 = AV;
            PerfT *pt0 = PT;
            ahead_bot = *b;
            aim_prepare(&ahead_bot);
            AV = av0;
            PT = pt0;
            walk_in(&ahead_bot, k, b->car, &j->in);
            j->in.pt = b->perf.ok ? &b->perf : &j->in.av->perf;
        }
        memset(&j->env, 0, sizeof(j->env));
        j->env.pt = j->in.pt;
        j->env.ver = j->in.pt_ver;
        j->env.cl_on = 1;
        j->env.cl = j->in.cl;
        j->done = 0;
        j->on = 1;
        g_walk_ahead++;
        sim_work_push(g_ahead_n++, walk_item, 0, k);
    }
}

/* "mechlog" (above): the cars whose mechanical state changed since their last line, the player's car under the AI
   included. */
static void mech_notes(void) {
    static const char *const why[] = {"none", "drag", "front-wing", "rear-wing", "wheel", "engine", "brakes", "gearbox",
                                      "suspension", "removed", "repair", "hub"};
    int i;
    if (!g_mech_log) return;
    for (i = -1; i < g_count; i++) {
        Bot *b = i < 0 ? &g_bot[PL_ID] : &g_bot[i];
        const PhysMechWhy *w = &b->mwhy;
        char line[320];
        size_t n;
        if ((i < 0 && !g_pl_ai) || b->mech == b->mech_seen) continue;
        n = (size_t)snprintf(line, sizeof(line),
                             "mech: t=%.2f %s%d %d->%d why=%s j=%.0f surf=%d at=(%.2f %.2f %.2f) dx=%.3f st=%d v=%.1f x=%.2f z=%.2f wp=%d lap=%d",
                             g_clock, i < 0 ? "player" : "ai", i < 0 ? 0 : i, b->mech_seen, b->mech,
                             w->why >= 0 && w->why <= PHYS_MECH_HUB ? why[w->why] : "?", w->j, w->surf, w->at[0], w->at[1],
                             w->at[2], b->dmg_x, b->state, b->speed, b->pos[0], b->pos[2], b->wp, b->laps);
        b->mech_seen = b->mech;
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
        memcpy(g_reloc_buf + g_reloc_len, line, n);
        g_reloc_len += n;
        g_reloc_buf[g_reloc_len++] = '\n';
        g_reloc_buf[g_reloc_len] = 0;
    }
}

/* Test word "lanefollow" (ai_test_lane_watch): the journal of the AI cars behind the human player in the lane. */
static int g_lf_watch;
static void lf_journal(void);

/* ~Dry Line (water.h): the loaded car's wheels of this tick dry the cells under them at the step's end (race.c
   step_field: no worker runs then, and no pass of this step read the change), in the order the cars come; and its
   line's wetness, what its wheels met (their cells') over the last lap's length: each tick moves it toward the
   wheels' mean by the distance they rolled over that length (an exponential mean over a lap), read by its next
   once-a-second update and its weather's tyres. */
/* Test word "drylog" (port tool, ~Dry Line): once a second for the first four AI cars and the player's under the AI,
   one line "dry:" in the relocations' journal: its line's wetness and each wheel's distance to the AIW's wet line (the
   lateral table's d), the surface's wetness under it and the lateral table's there (the game's). Steps' thread only;
   it reads, never writes, the simulation. */
static int g_dry_log;

void ai_test_drylog(int on) {
    g_dry_log = on;
}

static void dry_line_out(const char *line, size_t n) {
    if (n >= 400) n = 399;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

static void dry_note(Bot *b, int car, const WaterDryWheel dw[4], const float cellw[4], int m) {
    char line[400];
    size_t n;
    int k, hint = b->wp;
    if (car >= 0 && b->laps != b->dry_laps) {
        /* every car's laps (the field's lap times as the drying goes), its compound */
        const AiVeh *v = veh_of(b);
        b->dry_laps = b->laps;
        n = (size_t)snprintf(line, sizeof(line), "drylap: t=%.2f %s%d lap %d last %.3f wline %.3f w_on %.3f compound %s", g_clock, car == 0 ? "player" : "ai",
                             car == 0 ? 0 : car - 1, b->laps, b->last_lap, b->wline, weather_wet_on(),
                             v && v->cmp && b->compound >= 0 && b->compound < v->ncmp ? v->cmp[b->compound].name : "?");
        dry_line_out(line, n);
    }
    if ((car > 4 && car != 0) || car < 0 || !dw) return;
    if (g_clock >= b->dry_log_t && g_clock < b->dry_log_t + 1.0f) return;
    b->dry_log_t = g_clock;
    n = (size_t)snprintf(line, sizeof(line), "dry: t=%.2f %s%d lap %d v %.1f wline %.3f w_on %.3f w_off %.3f wheels (d, cell, table):", g_clock,
                         car == 0 ? "player" : "ai", car == 0 ? 0 : car - 1, b->laps, b->speed, b->wline, weather_wet_on(), weather_wet_off());
    for (k = 0; k < 4 && n < sizeof(line); k++) {
        TrackPoint p;
        float pt[3] = {dw[k].x, 0, dw[k].z}, d = -1.0f, wx, wz;
        int i;
        if (!(m & (1 << k))) {
            n += (size_t)snprintf(line + n, sizeof(line) - n, " -");
            continue;
        }
        pt[1] = b->pos[1];
        i = track_nearest_wp(pt, hint, 0);
        if (i >= 0 && track_line(i, &p)) {
            /* the wet line's point: wp_pos (the dry line E less its latitude) plus the wet latitude */
            wx = p.x + p.px * (p.wet - p.dry);
            wz = p.z + p.pz * (p.wet - p.dry);
            d = fabsf((pt[0] - wx) * p.px + (pt[2] - wz) * p.pz);
            hint = i;
        }
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %.2f %.3f %.3f", d, cellw[k], d >= 0.0f ? weather_wet_at(d) : -1.0f);
    }
    if (n >= sizeof(line)) n = sizeof(line) - 1;
    if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
    memcpy(g_reloc_buf + g_reloc_len, line, n);
    g_reloc_len += n;
    g_reloc_buf[g_reloc_len++] = '\n';
    g_reloc_buf[g_reloc_len] = 0;
}

static void dry_wheels(Bot *b, int car, float dt) {
    WaterDryWheel dw[4];
    int m = phys_dry_wheels(dt, dw), k, n = 0;
    float sum = 0, ds = 0, L = track_lap_length(), cw[4] = {-1, -1, -1, -1};
    for (k = 0; k < 4; k++) {
        float s;
        if (!(m & (1 << k))) continue;
        s = water_surface_wet(dw[k].x, dw[k].z);
        cw[k] = s;
        if (s >= 0.0f) {
            sum += s;
            ds += dw[k].ds;
            n++;
        }
    }
    /* the game's drying of a car over its path's band, for the reference lap's time a metre (water.h) */
    if (water_dry_any()) water_dry_car(car, dw, m, weather_lat_band() * ai_ref_lap());
    if (n > 0) {
        float mean = sum / (float)n, f = L > 1.0f ? ds / (float)n / L : 1.0f;
        if (b->wline < 0.0f) b->wline = mean;
        else b->wline += (mean - b->wline) * (f < 1.0f ? f : 1.0f);
    }
    if (g_dry_log) dry_note(b, car, dw, cw, m);
}

/* ---- the multiplayer's remote cars (ai.h AiRemote; spec_multijoueur 11, 12) ---- */

void ai_set_remote_kick(AiRemoteKickFn kick) {
    g_remote_kick_fn = kick;
}

float ai_rival_fade_cut(int index) {
    float f;
    if (index < 0 || index >= g_count || !g_bot[index].remote) return 0;
    f = g_bot[index].rm_fade;
    return f >= 1.0f ? 0 : f <= 0 ? 1.0f : 1.0f - f;
}

void ai_set_remote_source(AiRemoteFn pose, AiRemoteCrossFn cross) {
    g_remote_fn = pose;
    g_remote_cross_fn = cross;
}

void ai_set_remote(int index, int on) {
    Bot *b;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    b->remote = on != 0;
    b->rm_hidden = b->remote;
    b->rm_parts = 0x3FFFFu;
    b->rm_fade = 1.0f;
    b->rm_stop_on = b->rm_wheels_due = 0;
    if (b->slot >= 1 && b->slot - 1 < g_wk_room) g_wk_remote[b->slot - 1] = (unsigned char)b->remote;
}

int ai_remote(int index) {
    return index >= 0 && index < g_count && g_bot[index].remote;
}

/* A returning driver's laps given back to his remote car (spec_multijoueur 8.8: the server's record of a driver who left,
   the same name, Unique ID, VEH and upgrade code). */
void ai_remote_laps(int index, int laps) {
    if (index < 0 || index >= g_count || !g_bot[index].remote || laps < 0) return;
    g_bot[index].laps = laps;
}

void ai_net_temp_body(int index, int body) {
    if (index < 0 || index >= g_count) return;
    g_bot[index].tmp_body = body > 0 ? body : 0;
}

int ai_temp_bodies_off(void) {
    int i, n = 0;
    for (i = 0; i < g_count; i++) {
        if (!g_bot[i].tmp_body) continue;
        g_bot[i].tmp_body = 0;
        n++;
    }
    return n;
}

int ai_net_score_get(int index, AiNetScore *o) {
    const Bot *b;
    memset(o, 0, sizeof(*o));
    o->lap_start = -1.0f;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    o->laps = b->laps;
    o->lap_open = b->lap_open;
    o->s1 = b->s1;
    if (b->lap_open) o->lap_start = g_stamp[index];
    o->split[0] = b->cur_split[0];
    o->split[1] = b->cur_split[1];
    o->best = b->best;
    o->best_split[0] = b->best_split[0];
    o->best_split[1] = b->best_split[1];
    o->last = b->last_lap;
    return 1;
}

void ai_net_score_set(int index, const AiNetScore *s) {
    Bot *b;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    b->laps = s->laps;
    b->lap_open = s->lap_open;
    b->s1 = s->s1;
    if (s->lap_open) g_stamp[index] = s->lap_start;
    b->cur_split[0] = s->split[0];
    b->cur_split[1] = s->split[1];
    b->best = s->best;
    b->best_split[0] = s->best_split[0];
    b->best_split[1] = s->best_split[1];
    b->last_lap = s->last;
}

int ai_remote_hidden(int index) {
    return index >= 0 && index < g_count && g_bot[index].remote && g_bot[index].rm_hidden;
}

float ai_top_speed(int index) {
    const AiVeh *v;
    if (index < 0 || index >= g_count || !g_bot[index].car) return 0;
    v = veh_of(&g_bot[index]);
    return v && v != &g_veh0 ? v->top : 0;
}

int ai_fx_places(int index, float places[25][3], float rim_r[4], float engine_at[3]) {
    if (index < 0 || index >= g_count || !g_bot[index].car) return 0;
    return phys_fx_places(g_bot[index].car, places, rim_r, engine_at);
}

int ai_take_remote(int index, const PhysInner *in) {
    Bot *b;
    void *keep;
    int ok = 0;
    if (index < 0 || index >= g_count || !g_bot[index].remote) return 0;
    b = &g_bot[index];
    ai_set_remote(index, 0);
    b->rm_hidden = 0;
    b->rm_st_due = 0;
    if (b->car) {
        keep = xmalloc((size_t)g_bytes);
        phys_state_save(keep);
        phys_state_load(b->car);
        ok = phys_ai_resume_moving(b->gear, in);
        phys_state_save(b->car);
        phys_state_load(keep);
        free(keep);
    }
    return ok;
}

int ai_net_inner_get(int index, PhysInner *out) {
    Bot *b;
    void *keep;
    int ok;
    memset(out, 0, sizeof(*out));
    if (index < 0 || index >= g_count || !g_bot[index].car) return 0;
    b = &g_bot[index];
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    phys_state_load(b->car);
    ok = phys_ai_inner_get(out);
    phys_state_load(keep);
    free(keep);
    return ok;
}

int ai_net_gear(int index) {
    return index >= 0 && index < g_count ? g_bot[index].gear : 0;
}

void ai_remote_status(int index, int status, int why, float finish_t) {
    Bot *b;
    if (index < 0 || index >= g_count || !g_bot[index].remote) return;
    b = &g_bot[index];
    /* At its next tick, after the crossings received before it (the last lap's comes with the flag). */
    b->rm_st_due = status;
    b->rm_why_due = why;
    b->rm_t_due = finish_t;
}

static void remote_status_apply(Bot *b) {
    int status = b->rm_st_due, why = b->rm_why_due;
    float finish_t = b->rm_t_due;
    b->rm_st_due = 0;
    if (status == 1 && !b->finished) {
        /* Its flag (the first one: every car takes it at its next crossing, as a field car's). */
        b->finished = 1;
        b->finish_t = finish_t;
        b->finish_at = (float)(g_clock_s + 2.0);
        if (g_race.race) g_ai_flag = 1;
    } else if (status == 2 && b->retired != 2) {
        b->retired = 2;
        b->dnf_why = why;
    } else if (status == 3) {
        b->dq = 1;
    }
}

void ai_change_laps(int index, int delta) {
    if (index < 0 || index >= g_count || delta < -10 || delta > 10) return;
    g_bot[index].laps += delta;
    if (g_bot[index].laps < 0) g_bot[index].laps = 0;
}

int ai_grid_number(int index) {
    return index >= 0 && index < g_count ? g_bot[index].gnum : 0;
}

void ai_set_grid_number(int index, int gnum) {
    if (index >= 0 && index < g_count && gnum >= 0 && gnum <= GAME_SLOTS) g_bot[index].gnum = gnum;
}

/* A remote car's tick: its shown state from the remote source at the tick's clock, set on its car (its contacts read it
   there), its wheels and dashboard as its machine sent them, its waypoint found again from where it is shown, and the
   line crossings its own machine made (the game's: the machine that drives a car makes its crossings, spec_multijoueur
   12), scored as a field car's. Nothing is simulated: no controller, no pass, no wake. */
static void remote_tick(Bot *b, float dt, double clock, int release) {
    static const int bit[3] = {TRIGGER_FINISH, TRIGGER_SECTOR1, TRIGGER_SECTOR2};
    AiRemote r;
    int k, line, index = (int)(b - g_bot);
    double cross_t;
    float into;
    memset(&r, 0, sizeof(r));
    if (!g_remote_fn || !g_remote_fn(index, clock, &r) || !r.shown) {
        b->rm_hidden = 1;
        b->rm_collide = 0;
        b->speed = 0;
        memset(b->show_v, 0, sizeof(b->show_v));
        memset(b->show_w, 0, sizeof(b->show_w));
        return;
    }
    b->rm_hidden = 0;
    b->rm_collide = r.collide;
    b->rm_fade = r.fade;
    b->rm_parts = r.parts;
    memcpy(b->pos, r.pos, sizeof(b->pos));
    memcpy(b->rot, r.rot, sizeof(b->rot));
    memcpy(b->vel, r.vel, sizeof(b->vel));
    memcpy(b->show_v, r.cvel, sizeof(b->show_v));
    memcpy(b->show_w, r.cw, sizeof(b->show_w));
    memset(b->pl_shift, 0, sizeof(b->pl_shift));
    b->yaw = sim_atan2f(b->rot[6], b->rot[8]);
    b->speed = sqrtf(r.vel[0] * r.vel[0] + r.vel[1] * r.vel[1] + r.vel[2] * r.vel[2]);
    b->rpm = r.rpm;
    b->gear = r.gear;
    b->brake = r.brake;
    b->thr_out = r.throttle;
    b->cmd.steer = r.steer;
    b->cmd.throttle = r.throttle;
    b->cmd.brake = r.brake;
    /* The front wheels' angle: the steering times the lock the replay takes without one (race.c rp_wheels). */
    for (k = 0; k < 4; k++) {
        b->wsteer[k] = k < 2 ? r.steer * 0.35f : 0;
        if (dt > 0) b->wroll[k] += r.wheel[k] * dt;
        b->wspin[k] = r.wheel[k];
        b->woff[k][0] = b->woff[k][2] = 0;
        b->woff[k][1] = r.susp[k];
    }
    b->steer = b->wsteer[0];
    b->roll = b->wroll[0];
    b->state = r.in_pits ? ST_PIT : ST_TRACK;
    b->branch = r.in_pits ? b->branch : 0;
    if (b->car) {
        PhysSound ps;
        phys_state_use(b->car);
        phys_set_motion(r.pos, r.rot, r.vel, r.w);
        phys_ref_point(b->front_z, b->ref);
        phys_cg_world(b->cgw);
        /* What its sounds read (ai_sound): its gearbox from the wheels' spins and the throttle its machine sent, as the
           game's remote car (control type 2) and replayed car share it (spec_son 3.5, 4.4); until 4 December 2026 a
           remote car's stayed 0 and its gearbox was never heard. Sound only. */
        phys_sound_remote(r.wheel, r.throttle, &ps);
        b->snd_shaft = ps.shaft_rpm;
        b->snd_torque = ps.torque;
        b->snd_frac = ps.speed_frac;
        if (b->rm_wheels_due) {
            /* its stop's call: its wheel centres from R as the crew places its men (crew_track's, the car loaded) */
            PhysRival pr;
            float q[2];
            memset(&pr, 0, sizeof(pr));
            phys_state_rival(0, &pr);
            phys_aiw_q(b->front_z, q);
            for (k = 0; k < 4; k++) {
                b->crew_wheel[k][0] = pr.wc[k][0] - q[0];
                b->crew_wheel[k][1] = pr.wc[k][1];
                b->crew_wheel[k][2] = pr.wc[k][2] - q[1];
            }
            b->rm_wheels_due = 0;
        }
        phys_state_save(b->car);
    }
    reacquire(b);
    b->trig_met = 0;
    while (g_remote_cross_fn && g_remote_cross_fn(index, &line, &cross_t, &into)) {
        if (line < 0 || line > 2) continue;
        b->trig_met = bit[line];
        b->cross_t[line] = cross_t;
        /* The lap its machine timed at the line (its time into the lap there): opened from it when this machine has not
           seen the crossing that opened it (a race's first crossing from the grid, a machine's own lap out, is no timing
           point it sends), so that the lap counts here as there. */
        if (line == 0 && release && into > 5.0f && (!b->lap_open || !(b->s1 & 2))) {
            b->lap_open = 1;
            b->s1 = 3;
            g_stamp[index] = (float)(cross_t - into);
            b->lap_fuel = b->fuel;
        }
        if (bot_line(b)) line_event(index, clock);
        if (release) cross(b);
        b->trig_met = 0;
    }
    if (b->rm_st_due) remote_status_apply(b);
    if (bot_line(b)) line_event(index, clock);
    b->prev_valid = 1;
}

/* clock_s: the session's double at the tick; clock its float, the controller's copy (+0x5838, sub_425CC0). */
static void ai_tick(float dt, int release, float pit_vp, double clock_s, const float player_pos[3], float player_speed, int pit_open) {
    const float clock = (float)clock_s;
    int i, sec_due = 0, disc_due = 0;
    uint64_t prof_t0, prof_t1, aip_t0 = prof_now();
    /* The human's place while he drives (the pack's, drive_pos), the pit lane included; on the track only for every other
       rule (player_pos), as the port had it for all of them until 23 November 2026. */
    const float *drive_pos = player_pos, *reg_pos;
    if (player_pos && g_race.player_in_pits) player_pos = 0;
    g_player_on = player_pos != 0;
    g_pl_drive = drive_pos != 0;
    /* The game's once-a-second update of the AI cars (fuel, tyres, tables), every 360th step: every 40th tick. A new
       session restarts the count. The next one is a second after the last one due, met to half a tick: until 18 November
       2026 it was a second after the tick that met it, and the clock's rounding made that 41 ticks (1.025 s for each
       second of fuel, wear and warm-up). */
    if (g_sec_next > clock + 2.0f) g_sec_next = clock;
    if (dt > 0 && clock >= g_sec_next - 0.5f * dt) {
        sec_due = 1;
        g_sec_next += 1.0f;
        if (g_sec_next < clock) g_sec_next = clock + 1.0f;
    }
    /* Eight times a second, as the game's 45th step (sub_4625A0): the discs of the cars of the AI's physics
       (spec_objets_etat 7), every 5th tick, met the same way. */
    if (g_disc_next > clock + 1.0f) g_disc_next = clock;
    if (dt > 0 && clock >= g_disc_next - 0.5f * dt) {
        disc_due = 1;
        g_disc_next += 0.125f;
        if (g_disc_next < clock) g_disc_next = clock + 0.125f;
    }
    av_set(&g_veh0);
    if (g_pl_drive) {
        /* The player's car is the loaded one here: its place, the readers' point (g_pl_x), from the given pose; its
           point R. */
        float l[3];
        int k;
        phys_body(g_player_rival.pos, g_player_rival.rot, g_player_rival.vel);
        phys_place_offset(l);
        for (k = 0; k < 3; k++) g_pl_x[k] = drive_pos[k] + g_player_rival.rot[k] * l[0] + g_player_rival.rot[3 + k] * l[1] + g_player_rival.rot[6 + k] * l[2];
        if (!g_pl_ai) phys_ref_point(spin_front_z(0), g_pl_ref);
        drive_pos = g_pl_x;
        if (player_pos) player_pos = g_pl_x;
    }
    g_player_rival.id = -1;
    if (g_player_on && g_hold) g_player_rival.mass = phys_ai_mass();
    g_player_rival.box = g_veh0.box;
    memcpy(g_player_rival.lo, g_veh0.box_lo, sizeof(g_player_rival.lo));
    memcpy(g_player_rival.hi, g_veh0.box_hi, sizeof(g_player_rival.hi));
    memcpy(g_player_rival.cg, g_veh0.cg, sizeof(g_player_rival.cg));
    g_clock_s = clock_s;
    g_clock = clock;
    g_pit_open = pit_open;
    /* The lane's limit Vp as the game keeps it (flt_9D4B6C, race_pit_vp): the line speed of state 9, the wp_wpse point's
       speed, the caps' floor 0.9 Vp of state 8 (sub_425CC0, sub_429D50, sub_42C020). Until 26 November 2026 the port
       took km/h / 3.6f, one float above at 80 km/h. */
    g_pit_ms = pit_vp > 1.0f ? pit_vp : game_kph_ms(80.0f);
    /* The player's place along the lap and their crossings of the line (spec_safetycar 3.5), followed in the pit lane
       too: the order reads their timing sector (spec_classement 2). Before 12 November (night) it stopped at the lane
       entry and restarted at 0 at the exit. The queue still counts only their crossings on the track. */
    if (g_pl_timed && dt > 0) {
        if (player_line() && g_player_on) line_event(FORM_PLAYER, clock_s);
        if (g_fpl.tsec >= 1) g_fpl.ran = 1;
    } else if (!g_pl_timed) {
        g_fpl.seen = 0;
    }
    /* A race has its safety car in the session from the start, parked on [AUX] 1 (on a multiplayer client when the server
       says so, ai_net_sc). */
    if (g_race.race && !g_lead.loaded && !g_lead.tried && g_count > 0 && !g_sc_remote) {
        g_lead.tried = 1;
        sc_park_home();
    }
    /* The 0.8 s file starts when the pit exit opens, not during the red light. */
    if (release && g_pit_open) g_run += dt;
    if (g_pl_drive && dt > 0) {
        /* The player's acceleration 0.2 (|V + G 1 s| - |V|), G from the velocity change of the tick (at every waypoint
           step, sub_425CC0: the pit lane included), and their expected speed e = min(0.7 corner speed, max(0.8 v, e +
           0.7 available acceleration dt)) with their marks, on the track only. */
        float *vv = g_player_rival.vel, gx, gy, gz, s0, s1;
        gx = (vv[0] - g_pl_vprev[0]) / dt;
        gy = (vv[1] - g_pl_vprev[1]) / dt;
        gz = (vv[2] - g_pl_vprev[2]) / dt;
        s0 = sqrtf(vv[0] * vv[0] + vv[1] * vv[1] + vv[2] * vv[2]);
        s1 = sqrtf((vv[0] + gx) * (vv[0] + gx) + (vv[1] + gy) * (vv[1] + gy) + (vv[2] + gz) * (vv[2] + gz));
        if (s0 > 0.01f) g_player_acc = 0.2f * (s1 - s0);
        g_pl_gacc[0] = gx;
        g_pl_gacc[1] = gy;
        g_pl_gacc[2] = gz;
        memcpy(g_pl_vprev, vv, sizeof(g_pl_vprev));
        /* A slow human car's marks: not while the AI drives the player's car (its own are an AI car's, spec 4.6). */
        if (g_player_on && PT->ok && !g_pl_ai) {
            int w = nearest_branch(g_pl_x[0], g_pl_x[2], 0);
            if (w >= 0 && w < g_geo_n) {
                float ap = accel_at(sim_fmaxf(g_pl_ep, s0), g_kap[0][w], w), lim = 0.7f * corner_v(g_kap[0][w], w, 0);
                g_pl_ep += 0.7f * sim_fmaxf(ap, 0) * dt;
                if (g_pl_ep < 0.8f * s0) g_pl_ep = 0.8f * s0;
                if (g_pl_ep > lim) g_pl_ep = lim;
                {
                    TrackPoint wp, nx;
                    float vproj = 0, hd = 0;
                    if (wp_line(w, &wp) && wp.next >= 0 && wp_line(wp.next, &nx)) {
                        float sx = nx.x - wp.x, sz = nx.z - wp.z, sl = sqrtf(sx * sx + sz * sz);
                        if (sl > 1.0e-3f) vproj = (vv[0] * sx + vv[2] * sz) / sl;
                        hd = fabsf(wrap_pi(sim_atan2f(g_player_rival.rot[6], g_player_rival.rot[8]) - sim_atan2f(-sx, -sz)));
                    }
                    if (s0 > 40.0f || (g_pl_ep > 0.1f && s0 / g_pl_ep > 0.8f)) g_pl_tok = clock;
                    /* Only on the track (0x5978: the widths + 1 m at its waypoint; sub_425CC0 at the human car's
                       mark, as for an AI car's). */
                    float plat = point_lat(&wp, g_pl_x);
                    int pon = !(wp.width_l > 0.5f && wp.width_r > 0.5f) || (plat > -(wp.width_l + 1.0f) && plat < wp.width_r + 1.0f);
                    if (wp.branch == 0 && pon && (clock - g_pl_tok > 3.0f || hd > 0.7f) && g_pl_ep > vproj && wp.prev >= 0) {
                        TrackPoint b1;
                        int k2 = wp_line(wp.prev, &b1) && b1.prev >= 0 ? b1.prev : wp.prev;
                        TrackPoint pk;
                        if (k2 >= 0 && k2 < g_mk_n && wp_line(k2, &pk) && !pk.wpse) {
                            float lc = point_lat(&pk, g_pl_x), wdt = car_span(), vm = vproj > 0 ? vproj : 0;
                            if (g_mk_until[k2] >= g_clock_s) {
                                if (vm <= g_mk_v[k2]) {
                                    if (g_mk_lo[k2] <= g_mk_hi[k2] && lc - wdt < g_mk_lo[k2]) g_mk_lo[k2] = lc - wdt;
                                    if (g_mk_lo[k2] <= g_mk_hi[k2] && lc + wdt > g_mk_hi[k2]) g_mk_hi[k2] = lc + wdt;
                                    g_mk_v[k2] = vm;
                                    g_mk_who[k2] = -2;
                                }
                            } else {
                                g_mk_lo[k2] = lc - wdt;
                                g_mk_hi[k2] = lc + wdt;
                                g_mk_v[k2] = vm;
                                g_mk_who[k2] = -2;
                            }
                            g_mk_until[k2] = g_clock_s + 0.25f;
                            g_mk_gen++;
                        }
                    }
                }
            }
        }
    }
    if (g_form && dt > 0) form_track(dt, clock_s);
    if (dt > 0) yellow_tick(clock_s);
    if (g_form && release) {
        /* Green: the rolling field keeps its file to the line, no speed limit, line changes locked 4 to
           13.98 s; the formation is over. */
        int rolling = g_form == 2;
        for (i = 0; i < g_count; i++) {
            Bot *b = &g_bot[i];
            if (b->form == 17) {
                b->keep_file = 1;
                b->line_lock = clock + 0.02f * (float)(200 + game_rand() % 500);
                b->off1 = 0;
                /* Status 9 until the line; the cars ahead of the player are watched for a pass before it. */
                b->ystat = 9;
                b->yahead = g_fpl.on && b->fx > g_fpl.x + 1.0f;
            }
            b->form = 0;
            b->form_done = 0;
            b->force_on = 0;
            b->slot_armed = 0;
        }
        if (g_pl_ai) {
            Bot *b = &g_bot[PL_ID];
            if (b->form == 17) {
                b->keep_file = 1;
                b->line_lock = clock + 0.02f * (float)(200 + game_rand() % 500);
                b->off1 = 0;
                b->ystat = 9;
            }
            b->form = 0;
            b->form_done = 0;
            b->force_on = 0;
            b->slot_armed = 0;
        }
        if (rolling && g_fpl.on) {
            g_pl_ystat = 9;
            g_yel_track = 1;
            g_restart_head = -3;
        }
        g_fpl.on = 0;
        g_file_n[0] = g_file_n[1] = 0;
        g_form = 0;
        if (g_lead.on) g_sc_off = 4;
        g_lead.on = 0;
    }
    if (g_race.race && release && !g_start_done) {
        g_start_done = 1;
        start_lanes(player_pos, clock);
    }
    if (dt > 0) g_tick_n++;
    mech_notes();
    /* The rivals the player's step was given include every AI car: none of them may meet that list (it would meet
       itself); each AI step is given its own (set_traffic). */
    phys_set_rivals(0, 0);
    {
        int rate = (int)settings_value("AI to AI Collision Rate", 20.0f), every;
        if (rate < 1) rate = 1;
        if (rate > 40) rate = 40;
        every = (int)rintf(40.0f / (float)rate);
        if (every < 1) every = 1;
        if (every > 40) every = 40;
        g_aiai_due = g_tick_n % (unsigned)every == 0;
    }
    /* Drafting at 8 Hz, every 5th tick of 1/40 s (the game's step multiple of 45), from the cars as they are. */
    if (dt > 0 && g_tick_n % 5 == 0) draft_update();
    step_marks(clock, dt);
    if (dt > 0) order_step(player_pos);
    if (g_hold) phys_state_save(g_hold);
    ahead_begin(dt);
    walk_ahead_begin(dt);
    prof_t0 = prof_now();
    g_aip[AIP_PRE] += prof_t0 - aip_t0;
    if (dt > 0) g_aip_ticks++;
    /* The human player in the lane's register this tick (after his waypoint, order_step). */
    reg_pos = pl_register(drive_pos);
    /* The safety car first (the game steps it before the field), then the player's car when the AI drives it (slot 0),
       then the field. */
    for (i = -2; i < g_count; i++) {
        int is_sc = i == -2, is_pl = i == -1;
        Bot *b = is_sc ? sc_bot() : is_pl ? &g_bot[PL_ID] : &g_bot[i];
        PhysInput in;
        int self = is_sc ? SC_I : is_pl ? PL_ID : i, ymode;
        /* The human player for its traffic (drive_pos: the pit lane included) and its other rules (pp: on the track),
           the lane's register (pr: his waypoint on the pit branch). */
        const float *pp = is_pl ? 0 : player_pos, *pd = is_pl ? 0 : drive_pos, *pr = is_pl ? 0 : reg_pos;
        if (is_sc && g_sc_remote) {
            /* A multiplayer client's safety car: the server's, shown from its states. */
            if (g_lead.shown && b->car) {
                /* Its pose at the tick's start, which the drawing carries the pose from (pose_now). */
                memcpy(b->tpos, b->pos, sizeof(b->tpos));
                memcpy(b->trot, b->rot, sizeof(b->trot));
                sc_remote_tick(b, dt, clock_s);
            }
            continue;
        }
        if (is_sc && (!g_lead.shown || !b->car)) continue;
        if (is_pl && (!g_pl_ai || !b->car)) continue;
        if (is_pl) pl_sync(b, clock);
        veh_sel(b);
        memcpy(b->tpos, b->pos, sizeof(b->tpos));
        memcpy(b->trot, b->rot, sizeof(b->trot));
        b->brake = 0;
        if (b->remote && !is_sc && !is_pl) {
            remote_tick(b, dt, clock_s, release);
            continue;
        }
        int parked, slot_law = 0;
        float slot_want = 0;
        if (!b->plan_ready) plan_session(b);
        /* Stopped off its slot after the formation: put back every 6 s. */
        if (b->form_done && b->state == ST_GRID && g_form == 1 && clock >= b->mis_t + 6.0f) {
            b->mis_t = clock;
            if (!slot_aligned(b)) put_on_slot(b);
        }
        if (!is_sc && !is_pl && g_order_race && b->state != ST_GARAGE && b->state != ST_GRID && b->state != ST_STOP && g_place[i] > 0 &&
            g_clock >= b->form_next) {
            b->form_next = g_clock + 5.0f;
            form_check(b, g_place[i], g_field);
        }
        if (is_pl && b->state == ST_GRID && g_race.phase != g_pl_phase) {
            /* The player's car waiting (state 0, sub_430FC0): at the change of the session's phase to the green outside a
               race (the session's start: its pit exit turns green with it) the car's AI is reset (sub_42D560(-1), the
               player's car only: the field's cars wait in their garage, 13): racing now, it drives out of its garage.
               In a race the green below takes it from where it stands (6). */
            if (g_race.phase == 5 && !g_race.race) {
                pl_reset(b, 0, 0, 0, clock_s);
                ai_reloc_note(-1, "green-reset", b->pos, b->pos, b->leaving ? "(out of its garage)" : "");
            }
            g_pl_phase = g_race.phase;
        }
        if (is_pl && b->state == ST_GRID && g_race.phase == 3 && g_form && !b->form_done) {
            /* The formation's phase: a car waiting, not stopped on its slot after the formation (state 1), takes the
               formation's mode from where it stands (sub_430FC0: 20, then 17 or 24 by the start, sub_42C020), as the
               field's cars at the formation's start (ai_form_begin). */
            if (pits_at(b->pos)) {
                b->state = ST_TRACK;
                b->branch = 1;
                b->wp = near_on(b->pos, 1);
                if (b->wp < 0) b->wp = nearest_branch(b->pos[0], b->pos[2], 1);
            } else {
                leave_slot(b);
            }
            b->force_on = 0;
            if (g_fpl.on && !b->left_form) b->form = g_form == 1 ? 24 : 17;
        }
        if (b->state == ST_GRID && !release && g_race.race && g_race.lights_t0 >= 0 && b->car && g_hold && dt > 0) {
            grid_rev(b, dt);
            continue;
        }
        if (b->state == ST_GRID && release && (g_race.race || !is_pl)) {
            leave_slot(b);
            /* A race's first lap is timed from the green, as the player's: with the grid past the line, the first
               crossing completes lap 1 (it only opened the lap, one lap short in the order). */
            if (g_race.race && !b->lap_open && !is_pl) {
                b->lap_open = 1;
                g_stamp[i] = clock;
                b->lap_fuel = b->fuel;
            }
            if (g_race.race) b->s1 = 0;
        }
        if (b->finished == 1 && clock >= b->finish_at && b->state == ST_TRACK) b->want_pit = 1;
        if (b->state == ST_TRACK && b->start_off != 0) {
            /* The start lane holds for 100 m after the green, then fades 0.02 m per step. */
            if (b->start_run < 100.0f) {
            } else if (b->start_off > 0.02f) {
                b->start_off -= 0.02f;
            } else if (b->start_off < -0.02f) {
                b->start_off += 0.02f;
            } else {
                b->start_off = 0;
            }
        }
        /* Autocalibrate AI Mode: the start of the learning at the car's first tick of a test day (its phase 5 from the
           opening, sub_430FC0). */
        if (!is_sc && !is_pl && !b->lr_seen && g_race.kind == 0 && release) lrn_begin(b);
        /* Outside a race a car waits in its garage (state 0, sub_430FC0) until its first tick in the session's green
           (phase 5): then its garage's way out (13) without a delay. Nothing after that reads the phase or the pit exit's
           light (spec_stands 12): the end of the session (phase 8) holds no car in its garage; what keeps a car there is
           its session over (done: its status not 0 at its last stop, its relays used). Until 22 November 2026 the port
           held the field's cars in their garages by the exit's red light, before the green and after the end. */
        if (!is_sc && !g_race.race && g_race.phase == 5) b->green_go = 1;
        if (!is_sc && b->state == ST_GARAGE && !b->finished && !b->retired && release &&
            (g_race.race ? g_pit_open : b->green_go) && track_line_count() > 0 &&
            (g_race.race ? g_run >= b->release : (b->lr_go || garage_exit(b, clock, pr, player_speed) || exit_push(b)))) {
            b->lr_go = 0;
            /* Out of the garage: straight along GarOri with the wheel centred until GarageDepth from the
               spot, without the lane limit; then the lane line. */
            int br, join;
            b->state = ST_PIT;
            b->lane_out = 0;
            b->lane_entry = 0;
            b->outbound = 1;
            b->pit_mark = 1;
            b->to_box = 0;
            b->leaving = 1;
            b->exit_phase = 0;
            b->force_on = 0;
            b->stall_brake = 0;
            b->lat_set = 0;
            br = b->branch;
            join = lane_join(b, &br);
            if (join >= 0) {
                b->branch = br;
                b->wp = join;
            } else {
                b->wp = ahead_of(b, b->branch);
                if (b->wp < 0) b->wp = nearest_branch(b->pos[0], b->pos[2], b->branch);
            }
        }
        /* The port's animated crew of the car (crew_track): its stop over once it is back on the track or in its garage. */
        if (b->crew_on && (b->state == ST_TRACK || b->state == ST_GARAGE || b->state == ST_GRID)) b->crew_on = 0;
        if (b->state == ST_STOP && !g_race.race) {
            /* Outside a race the car leaves its stall for its garage once served (serve_home). */
            b->speed = 0;
            if (clock >= b->stop_until) serve_home(b);
        } else if (b->state == ST_STOP) {
            b->speed = 0;
            if (clock >= b->stop_until && g_pit_open && !lane_busy_behind(b, pr, player_speed)) {
                TrackPoint p;
                b->need_fuel = 1;
                /* Tyres and repair as the crew planned them, done with the fuel at the car's next step. */
                b->need_service = 1;
                b->last_burn = 0;
                b->state = ST_PIT;
                b->lane_out = 0;
                b->outbound = 1;
                b->to_box = 0;
                b->stall_brake = 0;
                /* Out of the stall: steer to full lock toward the lane (a target far past it, on the side away
                   from the stall) until 0.37 rad off the stall heading, then back to the lane line. */
                {
                    TrackPoint lane;
                    float side = 1.0f;
                    if (b->stop_wp >= 0 && wp_line(b->stop_wp, &lane)) side = point_lat(&lane, b->stall) > 0 ? 1.0f : -1.0f;
                    b->exit_phase = 10;
                    b->force_on = 1;
                    b->force_lat = -30.0f * side;
                }
                {
                    int br = b->branch, join = lane_join(b, &br);
                    if (join >= 0) {
                        b->branch = br;
                        b->wp = join;
                        b->lat_set = 0;
                    } else if (b->stop_wp >= 0 && wp_line(b->stop_wp, &p) && p.next >= 0 && p.next != b->stop_wp) {
                        b->wp = p.next;
                    } else {
                        b->wp = ahead_of(b, b->branch);
                    }
                }
            }
        }
        if (is_sc) sc_control(b, clock);
        if (!is_sc && !(AV->k > 0) && b->fuel < 0.3f && b->state == ST_TRACK) b->want_pit = 1;
        if (b->line_check > 0 && clock >= b->line_check) {
            b->line_check = 0;
            /* The learning car's lap first (sub_4316E0), then the pit decision. */
            lrn_lap(b);
            decide_pit(b);
        }
        if (!is_sc && (g_yel.pits_closed || g_yel.state == 2) && b->state == ST_TRACK && b->want_pit && !b->finished) {
            /* Pits closed by the caution (and in its state 2 the AI asks for no stop at all, sub_4277C0): a car not yet
               in the lane gives up its request; back in the queue. */
            b->want_pit = 0;
            if (b->yel == 14) b->yel = g_yel.state > 1 && b->ystat == 10 ? 21 : 0;
        }
        if (!is_sc && b->state == ST_TRACK && b->want_pit && b->stop_wp < 0) {
            b->state = ST_PIT;
            b->lane_out = 0;
            b->outbound = 0;
            b->to_box = 1;
        }
        if (is_pl && b->state == ST_GRID && b->car && g_hold && dt > 0) {
            /* The player's car waiting (state 0, sub_430FC0: brake 1, throttle 0, the wheel straight), on its own physics
               as every AI car of the game: one still moving when the AI took it stops so, and an engine stopped with the
               AI's starter armed (the getting in with AI Controls Driver, sub_595480 with 0) starts while it waits.
               (The port parks the field's waiting cars, at rest, without their physics.) */
            phys_state_use(b->car);
            pull_car(b);
            memset(&in, 0, sizeof(in));
            in.brake = 1.0f;
            wait_pedals(b, &in.throttle, &in.brake);
            b->brake = in.brake;
            b->thr_out = in.throttle;
            b->cmd = in;
            b->cmd_on = 1;
            phys_state_save(b->car);
            ahead_push(b, is_sc);
            continue;
        }
        parked = b->state == ST_STOP || b->state == ST_GRID || b->state == ST_GARAGE;
        if (b->state == ST_STOP && b->svc_jacks && b->car && g_hold && dt > 0) {
            /* Served at its stall: the game's AI car is no fixed thing there, its physics runs on, brake held, and the
               crew's jacks lift the ground under its wheels (sub_563220, sub_596180 as landmarks). */
            float lift[4];
            int w;
            /* The stop's time and the fuel's flow read the session's double (sub_563220, sub_560670: at 53 bits, the stop's
               time stored as a float). */
            jack_lifts(AV, svc_menu(b, AV), (float)(g_clock_s - b->svc_t0), b->svc_tyres, lift);
            /* ~Pit Crew Sets The Minimum Stop: a wheel the law has dropped held up until its crew's man is done */
            for (w = 0; w < 4; w++) {
                if (b->svc_hold[w] > 0 && b->svc_lifted[w] && clock >= b->svc_down0[w] && clock < b->svc_hold[w]) lift[w] = 0.096f;
            }
            phys_state_use(b->car);
            phys_ai_jacks(lift);
            if (b->svc_flow && g_clock_s > b->svc_flow_t0) {
                /* The fuel's flow (sub_563220): FuelTime[0] L/s from its start, up to the target. */
                phys_set_fuel(sim_fminf(b->fuel_target > 0 ? b->fuel_target : AV->cap, b->svc_from + (g_clock_s - b->svc_flow_t0) * AV->fill));
                b->fuel = phys_fuel();
            }
            memset(&in, 0, sizeof(in));
            in.brake = 1.0f;
            in.select_gear = 0;
            b->brake = 1.0f;
            b->thr_out = 0;
            b->cmd = in;
            b->cmd_on = 1;
            phys_state_save(b->car);
            ahead_push(b, is_sc);
            continue;
        }
        /* Every 5 s, every car the AI drives but the player's (sub_4316E0 -> sub_42B5B0: the AI's control type, a state
           above 4 and a current waypoint, in any session): the advantage memory fades. Until 23 November 2026 the port
           faded it with the race's form check only: outside a race an AI car's advantage never faded. */
        if (!is_pl && !parked && b->car && g_hold && dt > 0 && (b->state == ST_TRACK || b->state == ST_PIT) && b->wp >= 0 &&
            b->adv_next < clock) {
            b->adv_next = clock + 5.0f;
            fade_advantage(b);
        }
        if (parked || !b->car || !g_hold || !(dt > 0)) {
            if (parked) b->speed = 0;
            /* A car that finished the race, put away: 15 s later its driver has left it (bot_removal's rule for a car
               that stands still; a parked car's physics is not run). */
            if (parked && b->finished && !b->driver_out && dt > 0 && b->car) {
                b->rm_t += dt;
                if (b->rm_t > 15.0f) {
                    /* Its engine smoke goes out (every 15 s, in any session); in a race the driver leaves the car. */
                    b->rm_t = 0;
                    phys_state_use(b->car);
                    phys_ai_effects_off();
                    phys_state_save(b->car);
                    if (g_race.race) b->driver_out = 1;
                }
            }
            continue;
        }
        /* Its buffer is the live car until its save below (no copy; PORTING "Cost of the simulation"). */
        phys_state_use(b->car);
        if (!is_sc && !is_pl) crew_track(b, clock);
        if (b->svc_jacks) {
            /* The service is over: off its jacks. */
            static const float down[4] = {0, 0, 0, 0};
            phys_ai_jacks(down);
            b->svc_jacks = 0;
        }
        if (b->pend_on) {
            phys_apply_impulse(b->pend_imp, b->pend_pt);
            b->pend_on = 0;
        }
        pull_car(b);
        if (b->need_fuel) {
            phys_set_fuel(b->fuel_target > 0 ? b->fuel_target : AV->cap);
            b->need_fuel = 0;
            b->fuel = phys_fuel();
            b->lap_fuel = b->fuel;
        }
        if (b->need_service) {
            /* The tyres and the repair were done at the service's start (service_start): the crew's plan is over. */
            b->need_service = 0;
            b->svc_mask = b->svc_repair = 0;
        }
        if (b->leaving) {
            float ref[2], lx, lz;
            bot_ref(b, ref);
            lx = ref[0] - b->home[0];
            lz = ref[1] - b->home[2];
            if (lx * lx + lz * lz >= g_garage_depth * g_garage_depth) {
                b->leaving = 0;
                b->lat_set = 0;
                /* "lanelog": the end of the straight out of the garage, its speed (manual, "AI: the launch holds the
                   engine's speed (the game's rule)") */
                if (g_lane_log) lane_note(b, "garage-out", b->veh_file);
            }
        }
        if (b->exit_phase == 10 && fabsf(wrap_pi(b->yaw - b->stall_yaw)) > 0.37f) {
            b->exit_phase = 19;
            b->force_on = 0;
            b->lat_set = 0;
        } else if (b->exit_phase == 19) {
            TrackPoint cur;
            exit_line(b);
            if (b->wp >= 0 && wp_line(b->wp, &cur) && fabsf(wrap_pi(b->yaw - track_heading(&cur))) < 0.25f) b->exit_phase = 0;
        }
        /* The waypoint step's passage and search (sub_425CC0) run for every car at every AI tick (sub_4625A0), whatever
           its state: on the straight out of the garage too (state 11), where the nose passes the lane's waypoint it was
           given at once. Until 20 November 2026 the port held the waypoint there: the latitude and the flag "on the
           track" were measured again only at the end of the straight, nearer the lane, and the off-road throttle cap
           ended at the turn instead of past the next waypoint (the real game's recording 015). */
        reacquire(b);
        approach_stall(b);
        retire_check(b, clock);
        if (b->retired == 1) retire_aim(b);
        /* The line's wander rises from a reset; not for the player's car (spec_controle_ia 4.3: it stays 0). */
        if (b->wob_rho < 1.0f && !is_pl) b->wob_rho += dt;
        if (b->form || b->keep_file) {
            /* Formation and the run to the line: the parity line, set directly, no lateral offset. */
            b->line = b->fline;
            b->fade_w = 0;
            b->off1 = b->off2 = 0;
        }
        if (b->keep_file && !b->form) {
            /* Mode 7 (sub_42C020): a high side timer still running is held 1 s ahead, the low one always is: no pass
               on the low side, none on the high side while a car is there. */
            if (clock < b->side_hi) b->side_hi = clock + 1.0f;
            if (clock > b->side_lo) b->side_lo = clock + 1.0f;
        }
        /* The caution's mode this tick (its A below): the file's of the last tick, or 22 by the anti-contact rule. */
        ymode = b->yel;
        if (b->yel == 21 || b->yel == 22) yel_drive(b, self);
        /* t*: for 2 s after a car joins the caution queue, every car marks its own waypoint at its speed. */
        if (!is_sc && clock < g_tstar && b->state == ST_TRACK && !b->retired) post_full(b, self, 0.1f);
        aim_prepare(b);
        if (b->pro_o1) pl_prologue_offset(b);
        if (b->slot_armed) {
            slot_law = slot_approach(b, &slot_want);
            if (slot_law < 0) {
                phys_halt();
                capture(b);
                continue;
            }
        }
        arm_mistake(b);
        prof_t1 = prof_now();
        plan_speed(b, self);
        prof_add(PROF_AI_PLAN, prof_now() - prof_t1);
        {
            int k, slot = b->hist_i;
            if (slot < 0 || slot > 2) slot = 0;
            if (!b->hist_on) {
                for (k = 0; k < 3; k++) b->spd_hist[k] = b->h_now;
                b->hist_on = 1;
            }
            b->margin_h = sign_damper(b, blend3(b->spd_hist, slot, b->h_now, 2.0f, 1.5f, 1.0f, 4.5f));
        }
        /* A as the mode sets it before the traffic (sub_42C020): the file law in formation; in the caution queue the
           first file at least 0.8 Vf, the second file Vf until t* and at least 0.75 Vf with several lines, to the pits
           the file law alone. The traffic lowers it further; the anti-contact rule reads this one. */
        b->a_mode = 500.0f;
        if (b->form) b->a_mode = sim_fminf(b->a_mode, file_speed(b));
        /* The way down to a slot without its branch (the port's profile, slot_approach): with the file law. */
        if (slot_law == 2) b->a_mode = sim_fminf(b->a_mode, slot_want);
        if ((ymode == 21 || ymode == 22 || ymode == 14) && b->state == ST_TRACK) {
            float fs = file_speed(b);
            if (ymode == 22) fs = sim_fmaxf(fs, 0.8f * g_vf);
            if (ymode == 21) {
                if (clock < g_tstar && fs < g_vf) fs = g_vf;
                if (g_lines > 1 && fs < 0.75f * g_vf) fs = 0.75f * g_vf;
            }
            b->a_mode = sim_fminf(b->a_mode, fs);
        }
        prof_t1 = prof_now();
        traffic_step(b, self, pd, player_speed, clock, dt);
        prof_add(PROF_AI_TRAFFIC, prof_now() - prof_t1);
        if (is_sc) {
            /* Its traffic step keeps the lateral bounds only; A and B are what they were before it (spec_safetycar
               3.3.2). */
            b->cap_a = 500.0f;
            b->cap_b = 999999.0f;
        }
        b->cap_a = sim_fminf(b->cap_a, b->a_mode);
        /* ~Shared Stall Waits A Lap: held short of its taken stall (hold_for_stall), without the traffic's 5 m/s floor. */
        if (b->stall_hold) b->cap_a = sim_fminf(b->cap_a, b->hold_v);
        /* ~AI Careful In Pit Lane: behind a car in its path in the lane (lane_care), without the floor either. */
        if (b->care_on) b->cap_a = sim_fminf(b->cap_a, b->care_v);
        memset(&in, 0, sizeof(in));
        in.select_gear = choose_gear();
        /* Stopped at its stall this tick (approach_stall): the stop puts the gear in neutral at once (sub_429D50 ->
           sub_596240 -> sub_5952D0(0); the real game's recordings 035, 037 and 039: gear 0 from the row the car is set on
           its stall), as the service's tick does after it. */
        if (b->state == ST_STOP) in.select_gear = 0;
        in.ai_engine_cut = b->engine_cut;
        b->engine_cut = 0;
        aim_steer(b, &in);
        /* Each side free of a car alongside, for the next tick's bounds (sub_42D260; not the safety car). */
        if (!is_sc) {
            b->free_lo = clock > b->side_lo;
            b->free_hi = clock > b->side_hi;
        }
        /* The line part of the same block (sub_42D260, after the traffic, the lateral law, the steering and the pedals of
           the tick, sub_4318C0): the state 8's inside line, the preferred line; its change is read from the next tick on.
           The traffic's own requests of this tick (side by side with several lines) come first. Until 21 November 2026
           the port asked before the traffic, so the state 8's line 7 took the hold before the traffic's 9 or 7. */
        if (!is_sc && b->rec == REC_NONE && !b->retired && !b->form && !b->keep_file && b->yel != 21 && b->yel != 22)
            choose_line(b, self, pp, clock);
        if (b->leaving) in.steer = 0;
        if (b->rec == REC_BACK || b->rec == REC_UNSTICK) {
            /* Reverse: gear -1 and the steering mirrored. */
            in.steer = -in.steer;
            in.select_gear = -1;
        } else if (b->rec == REC_STOP) {
            in.steer = 0;
        }
        if (b->rec != REC_BACK && b->rec != REC_UNSTICK && b->state == ST_TRACK && phys_gear() < 1) in.select_gear = 1;
        if (!b->form && !is_sc) recover_step(b, clock);
        if (b->rec == REC_STOP) in.steer = 0;
        /* The marks of the recovery, the retirement and the return to health: the tick's (sub_42D260), before the passes. */
        if (!is_sc) warn_behind(b, self, clock, 0);
        {
            float hold, thr, brk, err, cut, bmax, coast, capb, x, v = b->speed;
            int slot, road, fwd = PT->drive == 2;
            slot = b->hist_i;
            if (slot < 0 || slot > 2) slot = 0;
            err = b->margin_h;
            {
                hold = phys_ai_hold(v);
                bmax = phys_ai_brake_max();
                /* The coasting band: the drag at the car's speed less what its wake takes away (sub_4217B0; drafting), at
                   least 0.05 (pedal_pass). */
                coast = PT->ok ? PT->kt * v * v / PT->m - drafting(b, PT) : 0.05f;
                thr = 1.0f;
                brk = 0;
                /* Planner pass: brake band 2 dt / f1, wide in a corner taken near the limit. */
                pedal_pass(err, 0.5f, 2.0f * dt / sim_fmaxf(b->f1, 0.01f), b, coast, hold, bmax, fwd, &thr, &brk);
                /* The stop at the stall (approach_stall) is the walk's own output (sub_429D50: throttle 0 and brake 1
                   among the planner's pedals), so the passes keep it and the brake scale below weighs it: above 20 m/s
                   f1 (0.5 on a lane outside a race), up to 1 at 15 m/s. The real game's recordings 035, 037 and 039 (the
                   stop 10 m past the stall at Brianza_JR, from 22 m/s): the brake 0.50 down to 20 m/s, then rising to 1.0
                   at 15 m/s. Until 23 November 2026 the port put the brake 1 after the scale, with the recovery's. */
                if (b->stall_brake || (b->stall_hold && b->hold_v < 0.5f) || (b->care_on && b->care_v < 0.5f)) {
                    thr = 0;
                    brk = 1.0f;
                }
                /* Steering cut, after the planner, not on front-wheel drive. */
                if (!fwd) {
                    cut = in.steer >= 0 ? in.steer : -in.steer;
                    if (cut > 0.2f) {
                        if (cut > 0.7f) cut = 0.7f;
                        if (v > 20.0f) thr *= 1.0f - 0.25f * cut;
                    }
                }
                /* Ceiling B (the pit limit enters here in the lane), then ceiling A. */
                capb = b->cap_b;
                if (!is_sc && b->state == ST_PIT && pit_limited(b) && g_pit_ms < capb) capb = g_pit_ms;
                if (is_sc) {
                    /* Its line speed Vf is a hard ceiling, never reset (in the lane going in, none), with a floor of
                       0.9 Vp while it wants the pits, 5 m/s otherwise. The ceiling only lifts in a lane it took from
                       the track since it asked for the pits (sub_42C020, state 8): leaving its place through the lane
                       ([AUX] 1, outbound) it keeps Vf. */
                    float line_v = (b->state == ST_PIT && g_lead.want_pit && !b->outbound) ? 500.0f : g_vf;
                    float floor_v = g_lead.want_pit ? 0.9f * g_vp_form : 5.0f;
                    capb = sim_fmaxf(sim_fminf(capb, line_v), floor_v);
                    b->cap_b = capb;
                }
                /* While the safety car is out (its state's first byte, byte_B21C94; sub_426D90 at 0x426F58), every
                   controller, the safety car's own included: within 5 m/s of ceiling A and with the hold throttle h not
                   above the throttle, the throttle goes no higher than h (1 + x) under A or h (1 - x) + x over it,
                   x = 0.2 (A - v); before the passes of B and A. The queue behind the safety car thus closes on its
                   file law on a throttle near the hold one instead of the passes' full throttle and lift (spec_speed
                   3.4 point 6, the flag identified on 21 November 2026). Until then the port had no such step. */
                if (sc_is_on() && fabsf(v - b->cap_a) < 5.0f && hold <= thr) {
                    float x = (b->cap_a - v) * 0.2f, t = x <= 0 ? hold * (x + 1.0f) : hold * (1.0f - x) + x;
                    if (t < thr) thr = t;
                }
                pedal_pass(capb - v, 0.5f, 2.0f * dt, b, coast, hold, bmax, fwd, &thr, &brk);
                pedal_pass(b->cap_a - v, 0.5f, sim_fmaxf(dt, 0.5f - 0.02f * (float)b->queue), b, coast, hold, bmax, fwd, &thr, &brk);
                slip_freeze_mark(b, dt);
                if (g_clock > b->place_t + 1.0f) slip_reaction(b, &thr);
                if (g_clock < b->half_brk_until) brk *= 0.5f;
                if (g_clock < b->half_thr_until) thr *= 0.5f;
                road = b->aim_ok ? b->on_track : 1;
                if (!road && thr > 0.8f) thr = 0.8f;
                /* Brake scale above 15 to 20 m/s: f1 + 0.1 per m/s behind the target. */
                x = sim_fminf(1.0f, b->f1 + 0.1f * sim_fmaxf(-err, 0));
                if (v > 20.0f) {
                    brk *= x;
                } else if (v > 15.0f) {
                    float w = (20.0f - v) / 5.0f;
                    brk *= w + x * (1.0f - w);
                }
                {
                    float t = b->l0, up;
                    if (b->wp >= 0 && b->wp < AV->lim_n && AV->lim && AV->lim[b->wp] < t) t = AV->lim[b->wp];
                    if (t > 80.0f) t = 80.0f;
                    t *= 0.92f;
                    up = b->rec_target + sim_fmaxf(b->a_m, 0) * dt;
                    if (t > up) t = up;
                    /* Held to ceiling B as the pedals left it (sub_4318C0 at 0x431B6C, after sub_426D90): in the lane B
                       is lowered to the line speed Vp there (sub_422610), so the expected speed, and with it the next
                       tick's acceleration a_m and the throttle's band max(a_m, 0.1) x 0.5, is the one at Vp. The real
                       game's recordings 035, 037 and 039: the lane held at 22.04 m/s (BMW) and 22.07 (Hammer) for a Vp
                       of 22.22, the hold throttle reached 0.15 to 0.18 m/s under it. Until 23 November 2026 the port
                       held it to B without the lane's limit: the expected speed was the walk's (up to 73.6 m/s), its
                       acceleration small, the band narrow, the lane held at 22.18 and 22.12. */
                    if (t > capb) t = capb;
                    /* In the caution queue the file law is the expected speed: a car at Vf is not a slow car. */
                    if (b->yel && b->yq && t > b->cap_a) t = b->cap_a;
                    b->rec_target = t;
                }
                /* Top gear: the throttle held to 0.65 + 0.35 pace once past (1 + pace) / 2. */
                {
                    float pc = b->pace_now > 0 ? b->pace_now : 1.0f;
                    if (phys_gear() >= phys_gear_count() && thr > 0.5f * (1.0f + pc) && thr > 0.65f + 0.35f * pc) thr = 0.65f + 0.35f * pc;
                }
                /* Recovery and retirement pedals replace the driving ones before the smoothing. */
                if (b->rec == REC_BRAKE || b->rec == REC_STOP || (b->retired == 1 && retire_braking(b))) {
                    thr = 0;
                    brk = 1.0f;
                } else if (b->rec == REC_BACK) {
                    float gw[4];
                    phys_wheel_grip(gw);
                    thr = 1.0f;
                    brk = (b->speed >= 4.0f && (gw[2] <= 0.9f || gw[3] <= 0.9f)) ? 1.0f : 0;
                }
                if (slot_law == 1) {
                    /* Last 10 m to the slot: too fast, brake 0.8 - r under r = 0.5 and throttle hold x r;
                       too slow, throttle hold x r' + (1 - r'). */
                    float h = phys_ai_hold(v);
                    if (v > slot_want) {
                        float r = slot_want > 0 ? slot_want / v : 0;
                        brk = r < 0.5f ? 0.8f - r : 0;
                        thr = h * r;
                    } else {
                        float r = slot_want > 1.0e-3f ? v / slot_want : 0;
                        brk = 0;
                        thr = h * r + (1.0f - r);
                    }
                }
                thr = blend3(b->thr_hist, slot, thr, 3.0f, 2.0f, 1.0f, 6.0f);
                brk = blend3(b->brk_hist, slot, brk, 3.0f, 2.0f, 1.0f, 6.0f);
                if (brk < b->brk_hist[slot]) brk = b->brk_hist[slot];
            }
            b->hist_i = (slot + 1) % 3;
            if (thr < 0) thr = 0;
            if (thr > 1.0f) thr = 1.0f;
            if (brk < 0) brk = 0;
            if (brk > 1.0f) brk = 1.0f;
            in.throttle = thr;
            in.brake = brk;
        }
        b->brake = in.brake;
        b->thr_out = in.throttle;
        if (in.select_gear == 1 && g_race.race && g_race.t_start >= 0 && clock < g_race.t_start + 1.0f && phys_ai_first_gear_ready()) {
            /* First gear from neutral in a race in the second after the green (sub_5952D0, from the gearbox of the AI's
               controller sub_4318C0): the change takes 0.22 + 0.03 nu, nu the shared table's next, drawn here at the request
               on the steps' thread, in the controllers' order, before the passes (spec_ai_physics 19). */
            in.ai_first_timer = particles_nu() * 0.03f + 0.22f;
        }
        /* Every controller reads the same physics snapshot; the cars move afterwards, all together. */
        b->cmd = in;
        b->cmd_on = 1;
        phys_state_save(b->car);
        /* Stage E: its passes on a worker while the next controllers run. */
        ahead_push(b, is_sc);
    }
    prof_add(PROF_AI_CTRL, prof_now() - prof_t0);
    /* Stage E: the cars' passes run ahead are done (nothing without workers). */
    prof_t1 = prof_now();
    ahead_end();
    if (g_wab_t0) {
        /* The A/B of the walks ahead (~AI Walk Ahead -1). */
        g_wab.us[g_wab_mode] += prof_now() - g_wab_t0;
        g_wab.ticks[g_wab_mode]++;
        g_wab_t0 = 0;
        if (++g_wab.n >= WAB_BLOCK) {
            g_wab.n = 0;
            if (++g_wab.block >= WAB_BLOCKS) g_wab.kept = g_wab.us[1] * (uint64_t)g_wab.ticks[0] < g_wab.us[0] * (uint64_t)g_wab.ticks[1];
        }
    }
    prof_add(PROF_AI_PHYS, prof_now() - prof_t1);
    /* The game's general pass (spec_contact 16.1): every car first advances to the tick's end, without its collision pass
       (its passes run ahead on a worker, else here); then every car runs its pass in the game's order, the safety car,
       the player's car (slot 0), the field, each one meeting the others as they stand, a car struck taking its share at
       once in its state (cur). */
    for (i = 0; i < g_cap + 2; i++) g_bot[i].cur = 0;
    for (i = -2; i < g_count; i++) {
        int is_sc = i == -2, is_pl = i == -1;
        Bot *b = is_sc ? sc_bot() : is_pl ? &g_bot[PL_ID] : &g_bot[i];
        AiAhead *ah = &g_ahead[is_sc ? SC_I : is_pl ? PL_ID : i];
        uint64_t aip_c0;
        int ahead;
        if (!b->cmd_on) continue;
        aip_c0 = prof_now();
        veh_sel(b);
        /* Its passes done ahead stand unless a car owes it an impulse from the player's step (they ran without it). */
        ahead = ah->on && !b->pend_on;
        if (ah->on && !ahead) g_ahead_redone++;
        if (ahead) g_ahead_cars++;
        ah->on = 0;
        if (ahead) {
            b->fuel0 = phys_state_fuel(b->car);
            b->mv = ah->r;
            b->cur = ah->buf;
            /* The sides of its bottom's sparks, drawn here at its turn as the game draws them in its passes (effects). */
            phys_ai_bottom_sides(ah->buf);
            g_aip[AIP_SETUP] += prof_now() - aip_c0;
            prof_count(PROFC_AI_PASSES, ah->passes);
            continue;
        }
        phys_state_use(b->car);
        if (b->pend_on) {
            /* An impulse the player's step owes it (spec_contact 8), before its own passes. */
            phys_apply_impulse(b->pend_imp, b->pend_pt);
            b->pend_on = 0;
        }
        b->fuel0 = phys_fuel();
        phys_set_ai_wake(b->wake);
        {
            /* AI physics passes of 1/(40 N) s, N = AIMinPassesPerTick (+1 when spinning). */
            int n = spin_passes(), passes = ai_call_passes_of(dt, n);
            uint64_t t1 = prof_now();
            g_aip[AIP_SETUP] += t1 - aip_c0;
            if (passes < n) passes = n;
            if (!phys_step_ai_move(&b->cmd, dt, passes, &b->mv)) b->mv.ok = 0;
            /* The sides of its bottom's sparks, drawn right after its passes as the game draws them in them (effects). */
            phys_ai_bottom_sides(0);
            prof_add(PROF_AI_PHYS, prof_now() - t1);
            prof_count(PROFC_AI_PASSES, passes);
        }
        phys_state_save(b->car);
        b->cur = b->car;
    }
    /* The objects advance once every car has (sub_4441B0): the awake list in its order, each car put back in the grid's
       cells where it stands, each awake object integrated (spec_contact 17.1). */
    if (dt > 0) {
        Bot *sc = sc_bot();
        if (g_coll_player && g_hold) grid_place(AI_GRID_PLAYER, g_hold);
        else if (g_pl_ai && g_bot[PL_ID].car) grid_place(AI_GRID_PLAYER, g_bot[PL_ID].cur ? g_bot[PL_ID].cur : g_bot[PL_ID].car);
        else if (g_hold) grid_place(AI_GRID_PLAYER, g_hold);
        if (sc->car) grid_place(AI_GRID_SC, sc->cur ? sc->cur : sc->car);
        for (i = 0; i < g_count; i++) {
            if (g_bot[i].car) grid_place(AI_GRID_FIELD + i, g_bot[i].cur ? g_bot[i].cur : g_bot[i].car);
        }
        objects_set_clock(clock);
        objects_advance(clock);
    }
    for (i = -2; i < g_count; i++) {
        int is_sc = i == -2, is_pl = i == -1;
        Bot *b = is_sc ? sc_bot() : is_pl ? &g_bot[PL_ID] : &g_bot[i];
        PhysInput in;
        float before;
        uint64_t aip_c0, aip_c1;
        if (is_pl && !g_pl_ai) {
            /* The player's car, driven by the player: its pass at its place in the order, on its state of this step
               (g_hold, the step being stopped at its 9th, ai_general_pass). */
            if (g_coll_player && g_hold) {
                uint64_t t1 = prof_now();
                phys_state_use(g_hold);
                set_traffic(PL_HUMAN);
                phys_set_ai_track(0, g_form != 0);
                phys_set_pass_self(-1, 0);
                phys_set_pass_front(spin_front_z(0));
                phys_set_pass_grid(AI_GRID_PLAYER);
                phys_player_pass();
                phys_set_rivals(0, 0);
                /* What the pass owes a remote car (the multiplayer's), its share given now, the player's car its source;
                   none off line (every other rival takes its share in its state at once). */
                g_react_by = -1;
                route_reactions();
                phys_state_save(g_hold);
                prof_add(PROF_AI_PHYS, prof_now() - t1);
            }
            continue;
        }
        if (!b->cmd_on) continue;
        aip_c0 = prof_now();
        g_aip_cars++;
        b->cmd_on = 0;
        veh_sel(b);
        in = b->cmd;
        phys_state_use(b->cur ? b->cur : b->car);
        memcpy(b->prev, b->pos, sizeof(b->pos));
        b->prev_valid = 1;
        before = b->fuel0;
        /* The safety car meets the others with Safety Car Collidable, as an AI car; it takes nothing from them
           (spec_contact 16.7). */
        if (is_sc && settings_value("Safety Car Collidable", 1.0f) < 1.0f) phys_set_rivals(0, 0);
        else set_traffic(is_sc ? SC_I : is_pl ? PL_ID : i);
        phys_set_pass_self(is_sc ? SC_I : is_pl ? PL_ID : i, is_sc);
        phys_set_pass_front(b->front_z);
        phys_set_pass_grid(is_sc ? AI_GRID_SC : is_pl ? AI_GRID_PLAYER : AI_GRID_FIELD + i);
        {
            PhysAiTrack t;
            ai_track_ctx(b, &t);
            phys_set_ai_track(&t, g_form != 0);
        }
        prof_t1 = prof_now();
        g_aip[AIP_SETUP] += prof_t1 - aip_c0;
        if (b->mv.ok) {
            phys_ai_pass(&in, dt, &b->mv);
        } else {
            /* A car not on the AI's model: its whole call here. */
            int n = spin_passes(), passes = ai_call_passes_of(dt, n);
            phys_set_ai_wake(b->wake);
            phys_step_ai(&in, dt, passes > n ? passes : n);
        }
        aip_c1 = prof_now();
        prof_add(PROF_AI_PHYS, aip_c1 - prof_t1);
        /* The lines its collision pass cut and met (spec_collisions_joueur 26); the player's car's go to race.c's timing. */
        b->trig = phys_trigger_bits(&b->trig_met);
        {
            /* The time of each line it met (sub_46C6F0 -> sub_595580): the vehicle's step instant, this tick's clock,
               less the part of the tick before the line. */
            int k;
            for (k = 0; k < TRIGGER_N; k++) {
                if (b->trig_met >> k & 1) b->cross_t[k] = g_clock_s - phys_trigger_part(1 << k);
                if (is_pl && (b->trig_met >> k & 1) && !(g_pl_trig >> k & 1)) g_pl_cross[k] = b->cross_t[k];
            }
        }
        if (water_any()) {
            /* ~Standing Water: its wheels of this tick throw their water out at the step's end (race.c step_field), never
               while another car's passes may read it */
            float wx[4], wz[4], ws[4], ww[4];
            int wm = phys_water_wheels(wx, wz, ws, ww), wi;
            for (wi = 0; wi < 4; wi++) {
                if (wm & (1 << wi)) water_eject_add(is_sc ? -1 : is_pl ? 0 : 1 + i, wx[wi], wz[wi], ws[wi] * dt, ww[wi]);
            }
        }
        if (water_surface_present()) dry_wheels(b, is_sc ? -1 : is_pl ? 0 : 1 + i, dt);
        else if (g_dry_log) dry_note(b, is_sc ? -1 : is_pl ? 0 : 1 + i, 0, 0, 0);
        if (is_pl) g_pl_trig |= b->trig_met;
        {
            /* Its passes' strongest record, for its hit sound (spec_contact 16.10). */
            float hj, hp[3];
            int hs;
            if (phys_take_hit(&hj, &hs, hp) && hj > b->hit_j) {
                b->hit_j = hj;
                b->hit_surf = hs;
                memcpy(b->hit_pt, hp, sizeof(b->hit_pt));
            }
            /* Its body scraping as its last collision pass left it (sub_59DD00 sets it, sub_5B2180 asks sound 39 each
               frame from it: spec_son 13.2); sound only. */
            phys_scrape_sound(&b->scr_vol, &b->scr_pitch, b->scr_pt);
        }
        if (!is_sc) {
            /* The effects of its tick (spec_effets 1, 3.2, 7.1): its backfire event, then its 40 Hz pass from its state
               (nothing of the car moves). The safety car is not a recorded car: no effects (port). */
            PhysFxEvents fev;
            phys_take_fx(&fev);
            if (fev.backfire) vfx_backfire(is_pl ? 0 : 1 + i, clock);
            if (fev.pass) {
                /* What the car's sounds read of its tick (ai_sound; nothing of the car changes). */
                PhysSound ps;
                phys_sound(&ps);
                b->snd_shaft = ps.shaft_rpm;
                b->snd_torque = ps.torque;
                b->snd_frac = ps.speed_frac;
            }
            if (fev.pass && (b->state != ST_GARAGE || (!is_pl && i == g_watched))) {
                PhysFx fx;
                phys_fx(&fx);
                if (!is_pl && i == g_watched) {
                    /* The tyre sounds of the car watched read its wheels of this tick (spec_son 3.1). */
                    int wi;
                    for (wi = 0; wi < 4; wi++) {
                        g_watch_tyre.g[wi] = fx.g[wi];
                        g_watch_tyre.fmax[wi] = fx.fmax[wi];
                        g_watch_tyre.vc[wi] = fx.vc[wi];
                        g_watch_tyre.roll[wi] = fx.ter[wi] ? fx.ter[wi]->snd_roll : 0;
                        g_watch_tyre.skid[wi] = fx.ter[wi] ? fx.ter[wi]->snd_skid : 0;
                    }
                    /* and what the force feedback reads of it (sub_4AA060 on the vehicle watched) */
                    phys_ffb_wheels(g_watch_tyre.omega, g_watch_tyre.contact, g_watch_tyre.surface);
                    g_watch_tyre.on = 1;
                }
                if (b->state != ST_GARAGE) {
                    /* Its discs' glow for its compact state (spec_objets_etat 7: a replay shows the recorded one). */
                    float glow[4];
                    int c;
                    for (c = 0; c < 4; c++) glow[c] = spin_body_disc_glow(b->body, c, b->disc_t[c]);
                    vfx_set_glow(is_pl ? 0 : 1 + i, glow);
                    vfx_pass(is_pl ? 0 : 1 + i, &fx, &fev, clock, 1.0f / 60.0f, in.throttle);
                }
            }
        }
        g_react_by = is_sc ? -2 : is_pl ? -1 : i;
        route_reactions();
        pull_car(b);
        phys_accel(b->acc);
        /* An aero hit or a lost wing in these passes changed the car's drag or downforce: its tables again, as the game
           builds them at once (sub_598D90 from sub_59B4F0 and sub_59B670; spec_degats_ia 1). */
        if (phys_ai_take_redo()) {
            perf_build(&b->perf);
            PT = &b->perf;
        }
        if (sec_due) {
            /* Once a second, as the game's 360th step: the tyres (wear, warm-up, grip), then every 5.5 + 2r s the car's
               own tables with that grip (spec_ia_pneus 1.1, 3.4). */
            phys_ai_line_wet(water_surface_present() ? line_wet_of(b) : -1.0f);
            phys_ai_second(1.0f);
            phys_ai_line_wet(-1.0f);
            /* Its failure timers run from the green, never while it is in a caution queue (status 10, sub_59E800 as a
               landmark). */
            phys_ai_failures(1.0f, release && b->ystat != 10);
            if (fabsf(clock - b->perf_ref) > 5.5f) {
                b->perf_ref = clock + 2.0f * (2.0f * unit_rand() - 1.0f);
                perf_build(&b->perf);
                PT = &b->perf;
            }
            pull_car(b);
        }
        if (disc_due) phys_ai_discs(0.125f);
        phys_ai_disc_temps(b->disc_t);
        if (g_tick_n % 5 == 0) {
            /* The safety car (slot 104) is in neither list of CrashRecovery nor of Vehicle Removal (sub_5A6E50 runs for
               slots 0 to 103 only, spec_replacements 8.1): broken under a caution it stays where it stands. */
            if (g_crash && !is_sc) crash_recovery(b);
            if (!is_sc) bot_removal(b, release);
        }
        if ((is_pl ? AV->burn1 : AV->burn) >= 0 && (is_pl ? AV->burn1 : AV->burn) != 1.0f && before > phys_fuel()) {
            phys_set_fuel(before - (before - phys_fuel()) * (is_pl ? AV->burn1 : AV->burn));
            b->fuel = phys_fuel();
        }
        if (b->keep_file && (b->trig_met & TRIGGER_FINISH)) {
            /* At the line, free racing; with one driving line the dry line is set at once and the file's latitude
               carried as the start-lane offset, which then fades 0.02 m per tick. */
            TrackPoint lp;
            b->keep_file = 0;
            if (g_lines <= 1 && b->wp >= 0 && wp_line(b->wp, &lp) && lp.branch == 0) {
                b->start_off = line_lat(&lp, b->fline) - lp.dry;
                b->start_run = 100.0f;
                b->line = 8;
                b->fade_w = 0;
            }
        }
        {
            int trig = b->trig_met;
            if (b->state != ST_PIT) b->lane_out = 0;
            if (g_lane_log && !is_sc && (trig & TRIGGER_PITIN)) {
                char d[64];
                snprintf(d, sizeof(d), "vmax=%.1f lane_d=%.1f", b->jl_vmax, lane_d(b->wp));
                lane_note(b, "xpitin", d);
            }
            /* The pit entry's line (the trigger XPITIN, code -11 of the message PITSTOP, sub_482890 -> event 4 of
               sub_4292C0, and sub_560290; out of the formation's phase): a car from the track takes the game's state 9
               here, its line speed Vp (pit_limited), the lane's file (pit_file), the floor of its ceilings back to 5 m/s,
               and its stop state (its rain light, ai_rain_forced). It asks there for the line of the AIW's pitlanepaths
               (its first value, 7 by default; rate 0.02, forced, the default hold), refused with one driving line unless
               it is the dry line 8 (or under the safety car). */
            if (!is_sc && (trig & TRIGGER_PITIN) && g_race.phase != 3 &&
                ((b->state == ST_PIT && !b->outbound) || (b->state == ST_TRACK && b->want_pit))) {
                b->lane_entry = 1;
                if (b->wp >= 0) line_ask(b, g_pit_path, 0.02f, 1, -1.0f);
            }
            if (!is_sc && (trig & TRIGGER_PITOUT)) pit_out_line(b);
            /* The record's byte 0x3DD9 (sub_46A5C0): the first intermediate crossed in a race's formation phase,
               whatever the car's state; the player's car takes it from its own timing (player_line, pl_sync). */
            if (!is_sc && !is_pl && g_race.race && g_race.phase == 3 && (trig & TRIGGER_SECTOR1)) b->sec1 = 1;
            /* Its sector and place along the lap; at the line, the queue's count (spec_safetycar 3.5). */
            if (is_sc && g_sc_cross_hook && b->trig_met) {
                /* The multiplayer's server: its safety car's crossings to the clients (slot 104's, spec_multijoueur 8.9). */
                int k;
                for (k = 0; k < 3; k++) {
                    if (b->trig_met >> k & 1) g_sc_cross_hook(k == 0 ? 0 : k, b->cross_t[k]);
                }
            }
            if (bot_line(b)) {
                if (is_sc) sc_line_event();
                else if (!is_pl) line_event(i, clock_s);
            }
            if (b->form == 24 && (trig & TRIGGER_FINISH)) {
                /* Before a standing start, the first crossing of the line arms the approach of the slot: any crossing,
                   in sector order or not (a car on a slot before the line crosses it at once from sector 0; armed
                   only at the in-order crossing, it passed its slot and went round again). */
                b->form = 25;
                /* Its slot aimed at, when it has one (slot_wp_of: none on an AIW without the slots' branches with
                   ~AI Parks On Its Grid Slot at 0, the game's 0x57BC left at 0). */
                b->slot_armed = b->slot_wp >= 0;
                b->slot_in = 0;
                b->arm_x = b->fx;
            }
        }
        if (is_sc && dt > 0) {
            g_lead.a = (b->speed - g_lead.v_prev) / dt;
            g_lead.v_prev = b->speed;
        }
        if (release && !is_sc && !is_pl) cross(b);
        /* The acceleration trend the others' gap keeping reads (+0x57C8, sub_425CC0 at each waypoint step, from the 40 Hz
           object): 0.2 (|V + A 1 s| - |V|), V the velocity and A the acceleration of the last pass (the force over the
           mass, b->acc), the form the human player's already had. In a corner the turn's acceleration counts:
           |V + A| - |V| is about the speed change plus a^2 / 2v of the lateral one, so a car cornering at a steady speed
           has a positive trend. Until 22 November 2026 the port took 0.2 x the change of the speed over the tick: about 0
           there, so behind a car in a corner the gap keeping's root (sub_420DE0) found a closing time and capped the
           target speed where the game's finds none. */
        if (dt > 0) {
            float s0 = sqrtf(b->vel[0] * b->vel[0] + b->vel[1] * b->vel[1] + b->vel[2] * b->vel[2]), u[3];
            int k;
            for (k = 0; k < 3; k++) u[k] = b->vel[k] + b->acc[k];
            b->acc_trend = 0.2f * (sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]) - s0);
        }
        if (g_lane_log && !is_sc) lane_journal(b, is_pl ? 0 : drive_pos, player_speed);
        /* Retiring and under 1 m/s, outside a race: to its garage at once (spec_erreurs 3.7: the relay planned, the
           fuel put back, the car put away). In a race the game leaves it where it stopped, engine cut, still in the
           race for the monitor, until Vehicle Removal records its retirement (bot_removal; sub_42B5B0, sub_4278F0 and
           sub_5A0DA0 as landmarks). The safety car has no such status: it stays at the roadside, still leading if it
           was. */
        if (!is_sc && b->retired == 1 && b->speed < 1.0f && !g_race.race) {
            b->retired = 2;
            park_home(b, "garage-retired");
        }
        if (!b->leaving && b->state != ST_STOP && b->state != ST_GARAGE) reacquire(b);
        if (b->state == ST_STOP) pull_car(b);
        if (b->cur && b->cur != b->car) {
            /* Its passes ran ahead in its AiAhead buffer, the live car now: that buffer becomes the car's and the old
               one takes the next tick's passes (the copy capture made, without copying). */
            AiAhead *own = &g_ahead[is_sc ? SC_I : is_pl ? PL_ID : i];
            void *was = b->car;
            b->car = b->cur;
            own->buf = was;
        }
        capture(b);
        /* The later passes of the tick give it their share in its own buffer now. */
        b->cur = b->car;
        aip_t0 = prof_now();
        g_aip[AIP_POST] += aip_t0 - aip_c1;
    }
    /* After every car's pass, the objects' own (sub_441ED0): objects against objects. */
    if (dt > 0) objects_pass(clock);
    for (i = 0; i < g_cap + 2; i++) g_bot[i].cur = 0;
    aip_t0 = prof_now();
    av_set(&g_veh0);
    /* The live car back: the player's, or its AI copy as the AI drove it. */
    if (g_pl_ai && g_bot[PL_ID].car) phys_state_load(g_bot[PL_ID].car);
    else if (g_hold) phys_state_load(g_hold);
    /* Test word "telem": the game sends its telemetry after the general pass while the AI drives the player's car. */
    if (g_telem.on && dt > 0 && g_pl_ai && g_bot[PL_ID].car) telem_row(&g_bot[PL_ID].cmd, dt);
    /* No car's buffer stays the live car after the tick (none is in use without g_hold: the copy kept as before). */
    phys_state_release();
    if (g_player_pend && g_player_on && !g_pl_ai) phys_apply_impulse(g_player_imp, g_player_pt);
    g_player_pend = 0;
    if (g_lf_watch && dt > 0) lf_journal();
    phys_set_rivals(0, 0);
    g_aip[AIP_END] += prof_now() - aip_t0;
}

/* Means per frame over `frames`: ticks, cars stepped per tick, the tick's parts in ms (before the controllers: the
   player's line, flags, drafting; per car before its physics: its state in, traffic, track; after it: reactions,
   tyres once a second, triggers, the line; after the field: the player's state back), the AI collision passes, the
   state copies (count and KiB). */
void ai_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    unsigned copies = 0, coll_us = 0, coll_n = 0;
    phys_prof_copies(&copies, &coll_n, &coll_us);
    snprintf(out, cap,
             "prof ai: %.2f ticks, %.1f cars/tick; pre %.2f, setup %.2f, post %.2f, end %.2f ms; coll %.2f ms (%.1f passes); state copies %.1f "
             "(%.0f KiB) per frame; corner speeds %.0f cached %.0f computed per frame (checked %u, differing %u); passes ahead "
             "(stage E) in %.2f ticks, %.1f cars a tick, %u redone",
             (float)g_aip_ticks * f, g_aip_ticks ? (float)g_aip_cars / (float)g_aip_ticks : 0.0f, (float)g_aip[AIP_PRE] / 1000.0f * f,
             (float)g_aip[AIP_SETUP] / 1000.0f * f, (float)g_aip[AIP_POST] / 1000.0f * f, (float)g_aip[AIP_END] / 1000.0f * f,
             (float)coll_us / 1000.0f * f, (float)coll_n * f, (float)copies * f, (float)copies * (float)phys_state_bytes() / 1024.0f * f,
             (float)g_cv_hits * f, (float)g_cv_miss * f, g_cv_checked, g_cv_bad, (float)g_ahead_runs * f,
             g_ahead_runs ? (float)g_ahead_cars / (float)g_ahead_runs : 0.0f, g_ahead_redone);
    {
        /* With the test word "statecheck": the states used in place and checked (physics.h). */
        char chk[160];
        size_t at = strlen(out);
        if (phys_state_check_line(chk, (int)sizeof(chk)) && at + 3 < cap) snprintf(out + at, cap - at, "; %s", chk);
    }
    {
        /* The braking walks run ahead: given, taken, walked again, waited for; checked against a walk here ("walkcheck"). */
        size_t at = strlen(out);
        if (at + 3 < cap)
            snprintf(out + at, cap - at, "; walks ahead %.1f per frame, taken %.1f, walked again %.1f, waited for %.1f%s", (float)g_walk_ahead * f,
                     (float)g_walk_taken * f, (float)g_walk_again * f, (float)g_walk_waits * f, g_walk_check ? "" : "");
        at = strlen(out);
        if (g_walk_check && at + 3 < cap) snprintf(out + at, cap - at, " (checked %u, differing %u)", g_walk_checked, g_walk_bad);
        at = strlen(out);
        if ((g_wab.ticks[0] || g_wab.ticks[1]) && at + 3 < cap)
            snprintf(out + at, cap - at, "; walks A/B us/tick here %.1f ahead %.1f%s", g_wab.ticks[0] ? (double)g_wab.us[0] / g_wab.ticks[0] : 0.0,
                     g_wab.ticks[1] ? (double)g_wab.us[1] / g_wab.ticks[1] : 0.0,
                     g_wab.kept < 0 ? " (measuring)" : g_wab.kept ? ", ahead kept" : ", here kept");
        g_walk_ahead = g_walk_taken = g_walk_again = g_walk_waits = 0;
    }
    g_ahead_runs = g_ahead_cars = g_ahead_redone = 0;
    memset(g_aip, 0, sizeof(g_aip));
    g_aip_ticks = g_aip_cars = 0;
    g_cv_hits = g_cv_miss = 0;
}

/* The AI runs on fixed ticks of 1/40 s, like rFactor: every per-tick step, rate and smoothing of the
   controller is set for that tick. A frame runs as many ticks as its time allows; the rest carries over. */
static void ai_update_ticks(float dt, int release, float pit_vp, double clock, const float player_pos[3], float player_speed, int pit_open);

/* At the player's 9th step (phys_set_general_pass): one AI tick, the cars advanced to that step and every pass run in
   the game's order, the player's at its place (spec_contact 16.1). 0 without a field: the player's step runs its own.
   Its time goes to the AI's line of the profile, not the player's. */
static int ai_general_pass(float t_into_call) {
    uint64_t t0, us;
    float pos[3], rot[9], speed;
    if (!g_hk.set || g_count <= 0 || g_pl_ai || !g_hold) return 0;
    t0 = prof_now();
    /* As the game's controllers at the 9th step (spec_contact 17.5): the player's car as its step left it, the session
       clock of that step; the race's state (green, pit lane, the player on the track) as the frame's logic last set
       it, which the game also runs once a frame, after its steps. */
    phys_pose(pos, rot);
    speed = phys_speed();
    g_player_prev_v = speed;
    g_coll_player = 1;
    ai_tick(AI_TICK, g_hk.release, g_hk.pit_vp, g_hk.clock + t_into_call, g_hk.has_pos ? pos : 0, speed, g_hk.pit_open);
    g_coll_player = 0;
    g_hk.ticked++;
    g_hk.t_last = t_into_call;
    us = prof_now() - t0;
    prof_add(PROF_AI, us);
    prof_sub(PROF_PLAYER, us);
    return 1;
}

/* Test word "aifuelat=T,L" (port tool, PORTING "AI: two cars of one stall"): at the session's clock T the tank of
   every AI car of the field set to L litres; "aifuelat=T,L,mates": only those of the player's pit. Their stops for
   fuel then fall on the same laps (the pit's queue, ~Shared Stall Waits A Lap); once a session (a restarted race sets
   it again: its clock goes back). With "fuelat=" (main.c) and the AI driving the player's car, both cars of a pit. */
static float g_tfuel_t = -1.0f, g_tfuel_l, g_tfuel_seen;
static int g_tfuel_mates, g_tfuel_done;

void ai_test_fuel_at(const char *text) {
    const char *t = text ? strstr(text, "aifuelat=") : 0;
    char tail[8] = "";
    g_tfuel_t = -1.0f;
    g_tfuel_done = 0;
    if (!t || sscanf(t + 9, "%f,%f,%7[a-z]", &g_tfuel_t, &g_tfuel_l, tail) < 2) {
        g_tfuel_t = -1.0f;
        return;
    }
    g_tfuel_mates = strcmp(tail, "mates") == 0;
}

static void test_fuel_step(float clock) {
    void *keep;
    char line[160];
    int i;
    if (g_tfuel_t < 0) return;
    if (clock < g_tfuel_seen) g_tfuel_done = 0;
    g_tfuel_seen = clock;
    if (g_tfuel_done || clock < g_tfuel_t || g_count <= 0 || !g_bytes) return;
    g_tfuel_done = 1;
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        if (!b->car || b->booted || (g_tfuel_mates && b->team != g_pl_pit)) continue;
        phys_state_load(b->car);
        phys_set_fuel(g_tfuel_l);
        b->fuel = phys_fuel();
        phys_state_save(b->car);
        snprintf(line, sizeof(line), "the tank set to %.1f L (aifuelat, pit %d)", b->fuel, b->team);
        stall_note(b, line);
    }
    phys_state_load(keep);
    free(keep);
}

void ai_update(float dt, int release, float pit_vp, double clock, const float player_pos[3], float player_speed, int pit_open) {
    uint64_t t0 = prof_now();
    int stepped;
    test_fuel_step(clock);
    stepped = phys_take_player_steps();
    phys_set_general_pass(ai_general_pass);
    phys_set_contact_hook(ai_contact);
    if (dt > 0) wet_line_step();
    if (stepped > 0 && g_hk.set && g_count > 0 && !g_pl_ai && g_hold && dt > 0) {
        /* The player's step ran this frame's ticks (ai_general_pass): none here; the pose between ticks goes on from
           the last one. */
        g_tick_acc = g_hk.ticked ? dt - g_hk.t_last : g_tick_acc + dt;
        if (g_tick_acc < 0) g_tick_acc = 0;
        if (g_tick_acc > AI_TICK) g_tick_acc = AI_TICK;
    } else {
        ai_update_ticks(dt, release, pit_vp, clock, player_pos, player_speed, pit_open);
    }
    g_hk.ticked = 0;
    g_hk.set = 1;
    g_hk.release = release;
    g_hk.pit_vp = pit_vp;
    g_hk.clock = clock;
    g_hk.has_pos = player_pos != 0;
    if (player_pos) memcpy(g_hk.pos, player_pos, sizeof(g_hk.pos));
    g_hk.speed = player_speed;
    g_hk.pit_open = pit_open;
    prof_add(PROF_AI, prof_now() - t0);
}

static void ai_update_ticks(float dt, int release, float pit_vp, double clock, const float player_pos[3], float player_speed, int pit_open) {
    int n, k;
    if (g_count <= 0 && !g_pl_ai) {
        phys_set_rivals(0, 0);
        return;
    }
    if (dt > 0.1f) dt = 0.1f;
    if (!(dt > 0)) {
        ai_tick(0, release, pit_vp, clock, player_pos, player_speed, pit_open);
        return;
    }
    g_player_prev_v = player_speed;
    g_tick_acc += dt;
    n = (int)(g_tick_acc / AI_TICK);
    for (k = 0; k < n; k++) {
        g_tick_acc -= AI_TICK;
        ai_tick(AI_TICK, release, pit_vp, clock - g_tick_acc, player_pos, player_speed, pit_open);
    }
    if (g_tick_acc < 0) g_tick_acc = 0;
}

/* The frame's game clock past the state the drawing reads (main.c: the time not yet stepped), ai_set_display_lead. */
static float g_disp_lead;

void ai_set_display_lead(float lead) {
    g_disp_lead = lead;
}

/* A car's pose carried dt seconds on (sub_5A6500, the game's frame update of every vehicle's graphics): the origin by
   v dt, the axes turned exactly by the spin w dt (a rotation about w, Rodrigues), dt held to [-1, 1] s. Display only:
   what the game draws, its cameras and effects read; nothing of the simulation. */
void ai_pose_carry(const float pos[3], const float rot[9], const float v[3], const float w[3], float dt, float out_pos[3],
                   float out_rot[9]) {
    float a2 = w[0] * w[0] + w[1] * w[1] + w[2] * w[2];
    int k;
    if (dt > 1.0f) dt = 1.0f;
    if (dt < -1.0f) dt = -1.0f;
    for (k = 0; k < 3; k++) out_pos[k] = pos[k] + v[k] * dt;
    if (a2 > 0) {
        float wl = sqrtf(a2), th = wl * dt, u[3] = {w[0] / wl, w[1] / wl, w[2] / wl}, c = sim_cosf(th), s = sim_sinf(th), r[9];
        int i;
        for (i = 0; i < 3; i++) {
            const float *e = rot + i * 3;
            float ue = u[0] * e[0] + u[1] * e[1] + u[2] * e[2];
            float x[3] = {u[1] * e[2] - u[2] * e[1], u[2] * e[0] - u[0] * e[2], u[0] * e[1] - u[1] * e[0]};
            for (k = 0; k < 3; k++) r[i * 3 + k] = e[k] * c + x[k] * s + u[k] * ue * (1.0f - c);
        }
        memcpy(out_rot, r, sizeof(r));
    } else {
        memcpy(out_rot, rot, 9 * sizeof(float));
    }
}

/* Pose between ticks for the steps' own readers (the player's rivals, the pit lane's checks, the replay's record, the
   player's car under the AI): carried on from the last tick by the step of that tick (no carry after a jump). A port's
   rule, kept as it was: the simulation reads it. The drawing reads pose_shown. */
/* The model's place from the object's pose (the drawn poses: pose_shown, ai_player_pose): the player's car under the AI
   draws its model pl_shift behind its object's frame (phys_player_shift: the full model's frame, as the game's object
   offset of the model, sub_5A1630 at 0x5A1E07). The place, the rivals and the controller keep the object's frame. */
static void pose_model(const Bot *b, float pos[3], const float rot[9]) {
    int k;
    for (k = 0; k < 3; k++) pos[k] -= rot[k] * b->pl_shift[0] + rot[3 + k] * b->pl_shift[1] + rot[6 + k] * b->pl_shift[2];
}

static void pose_now(const Bot *b, float pos[3], float rot[9]) {
    float a = g_tick_acc / AI_TICK, dx = b->pos[0] - b->tpos[0], dy = b->pos[1] - b->tpos[1], dz = b->pos[2] - b->tpos[2];
    int k;
    if (a > 1.0f) a = 1.0f;
    if (!(dx * dx + dy * dy + dz * dz < 25.0f)) a = 0;
    for (k = 0; k < 3; k++) pos[k] = b->pos[k] + (b->pos[k] - b->tpos[k]) * a;
    for (k = 0; k < 9; k++) rot[k] = b->rot[k] + (b->rot[k] - b->trot[k]) * a;
}

/* The pose drawn (the game's frame update of every vehicle's graphics, sub_5A6500): the state of its last tick carried
   to the frame's game clock by its velocity and spin, dt = the time since that tick (g_tick_acc, to the end of the
   steps) + the time not yet stepped (g_disp_lead). The drawing, its cameras and the effects read it. */
static void pose_shown(const Bot *b, float pos[3], float rot[9]) {
    static const float rest[3] = {0, 0, 0};
    /* A car standing in its garage, on the grid or at its stall is not stepped: it stands (its velocity of before it was
       put there is not its own any more). */
    int still = b->state == ST_GARAGE || b->state == ST_GRID || b->state == ST_STOP;
    ai_pose_carry(b->pos, b->rot, still ? rest : b->show_v, still ? rest : b->show_w, g_tick_acc + g_disp_lead, pos, rot);
    pose_model(b, pos, rot);
}

void ai_pose_shown(int index, float pos[3], float rot[9]) {
    if (index < 0 || index >= g_count) return;
    pose_shown(&g_bot[index], pos, rot);
}

int ai_sc_pose_shown(float pos[3], float rot[9]) {
    const Bot *b = sc_bot();
    if (!g_lead.shown || g_sc_body < 0 || !b->car) return 0;
    pose_shown(b, pos, rot);
    return 1;
}

void ai_player_pose_shown(float pos[3], float rot[9]) {
    pose_shown(&g_bot[PL_ID], pos, rot);
}

int ai_tick_state(int index, float rot[9], float w[3], float *since) {
    const Bot *b;
    if (index < 0) {
        if (!g_pl_ai) return 0;
        b = &g_bot[PL_ID];
    } else {
        if (index >= g_count) return 0;
        b = &g_bot[index];
    }
    memcpy(rot, b->rot, 9 * sizeof(float));
    memcpy(w, b->show_w, 3 * sizeof(float));
    *since = g_tick_acc;
    return 1;
}

int ai_weather_line(char *out, size_t cap) {
    TrackPoint p, q;
    size_t l;
    int i;
    if (!out || !cap) return 0;
    if (!track_line(0, &p)) p.dry = p.wet = 0;
    if (!wp_line(0, &q)) q.dry = 0;
    snprintf(out, cap, "ai weather: k %.3f, wp0 dry %.4f wet %.4f line %.4f, pass %d, compounds", g_wk, p.dry, p.wet, q.dry, g_wpass);
    for (i = 0; i < g_count; i++) {
        l = strlen(out);
        if (l + 8 >= cap) break;
        snprintf(out + l, cap - l, " %d", g_bot[i].compound);
    }
    return 1;
}

int ai_debug_line(int index, char *out, size_t cap) {
    const Bot *b;
    TrackPoint p;
    float cl = 0, hd = 0;
    if (index < 0 || index >= g_count || !out) return 0;
    b = &g_bot[index];
    /* Where the car really is across the road and its heading against the waypoint's. */
    if (b->wp >= 0 && wp_line(b->wp, &p)) {
        cl = point_lat(&p, b->pos);
        hd = wrap_pi(b->yaw - track_heading(&p));
    }
    snprintf(out, cap,
             "ai%d st=%d v=%.1f x=%.2f z=%.2f yaw=%.2f wp=%d lap=%d pit=%d box=%d out=%d lv=%d held=0 rec=%d ret=%d fin=%d "
             "fuel=%.1f lat=%.2f cl=%.2f hd=%.3f sw=%.3f ln=%d lo=%.1f hi=%.1f A=%.0f B=%.0f thr=%.2f brk=%.2f fm=%d fo=%d fx=%.0f g=%d L0=%.1f H=%.1f f1=%.2f kap=%.4f ys=%d yel=%d yq=%d fl=%d gr=%d rpm=%.0f veh=%d "
             "tw=%.4f wg=%.3f th=%.2f mc=%d dx=%.2f tb=%.2f ts=%d sp=%.0f pf=%d dr=%d wk=%.2f ct=%d cr=%d",
             index, b->state, b->speed, b->pos[0], b->pos[2], b->yaw, b->wp, b->laps, b->want_pit, b->to_box, b->outbound,
             b->leaving, b->rec, b->retired, b->finished, b->fuel, b->lat, cl, hd, b->steer, b->line, b->lo_b,
             b->hi_b, b->cap_a, b->cap_b, b->thr_out, b->brake, b->form, b->follow, b->fx, b->grid, b->l0, b->margin_h, b->f1,
             (b->wp >= 0 && b->wp < g_geo_n && g_kap[0]) ? g_kap[0][b->wp] : 0.0f, b->ystat, b->yel, b->yq, b->flaps, b->gear, b->rpm, b->veh,
             sim_fminf(sim_fminf(b->tread[0], b->tread[1]), sim_fminf(b->tread[2], b->tread[3])), sim_fminf(sim_fminf(b->wg[0], b->wg[1]), sim_fminf(b->wg[2], b->wg[3])),
             0.25f * (b->warm[0] + b->warm[1] + b->warm[2] + b->warm[3]), b->mech, b->dmg_x, b->perf.ok ? b->perf.lat[7] / sim_fmaxf(1.0f, veh_of(b)->perf.lat[7]) : 0.0f,
             b->tsec, b->fprog, b->pref, b->draft, sqrtf(b->wake[0] * b->wake[0] + b->wake[2] * b->wake[2]), b->ctest, b->crec);
    return 1;
}

/* Emulator test only ("aiwear", "aihit"): every AI car's tyres worn to tread w, or AI car index hit as by an
   aerodynamic impact of size a. The player's car stays the loaded one. */
/* Test word "aipit" (port tool, main.c): every AI car on the track asks for a stop now (its plan's service: fuel for its
   next relay, its menu's tyres), as at the decision 2 s past the line: a field's stops in one lap (the animated crews'
   tests, ~AI Pit Crews). */
void ai_test_pit(void) {
    int i;
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        if (b->state == ST_TRACK && !b->finished && !b->retired && !b->want_pit && !b->to_box) b->want_pit = 1;
    }
}

int ai_test_pit_car(int index) {
    Bot *b;
    if (index == -1) {
        if (!g_pl_ai) return 0;
        b = &g_bot[PL_ID];
    } else {
        if (index < 0 || index >= g_count || g_bot[index].remote) return 0;
        b = &g_bot[index];
    }
    if (b->state != ST_TRACK || b->finished || b->retired || b->to_box) return 0;
    b->want_pit = 1;
    return 1;
}

/* Test word "lanefollow=B,G[,E]" (port tool, main.c; manual "AI: the human player in the pit lane"): the human
   player's stall's lane point (the point of the pit branch 1 nearest his PitPos) and the lane distances the driving
   script reads; the trigger that puts his car on the pit branch ahead of an AI car going to a stall past his; the journal
   of the AI cars behind him in the lane. */
static int g_lf_said;

static int lf_stall_point(float stall[3], float *yaw) {
    int pit = g_pl_pit >= 0 ? g_pl_pit : 0, w;
    TrackPoint p;
    if (!track_pit(pit, stall, yaw)) return -1;
    w = nearest_branch(stall[0], stall[2], 1);
    if (w >= 0 && wp_line(w, &p) && p.branch != 1) w = -1;
    return w;
}

int ai_test_lane_probe(const float place[3], float look, AiLaneProbe *o) {
    TrackPoint p, q;
    float yaw, d, dx, dz, along = 0, rest;
    int w, s, cur, k;
    memset(o, 0, sizeof(*o));
    o->wp = -1;
    s = lf_stall_point(o->stall, &yaw);
    if (s < 0 || !g_lane_d) return 0;
    w = nearest_branch(place[0], place[2], 1);
    if (w < 0 || !wp_line(w, &p) || p.branch != 1) return 0;
    if (p.next >= 0 && wp_line(p.next, &q)) {
        dx = q.x - p.x;
        dz = q.z - p.z;
        d = sqrtf(dx * dx + dz * dz);
        if (d > 1.0e-3f) along = ((place[0] - p.x) * dx + (place[2] - p.z) * dz) / d;
    }
    o->wp = w;
    o->to_stall = lane_d(s) - (lane_d(w) + along);
    if (wp_line(s, &q)) o->stall_lat = point_lat(&q, o->stall);
    /* The lane's line point look metres on. */
    rest = look + along;
    cur = w;
    q = p;
    for (k = 0; k < 400 && rest > 0; k++) {
        TrackPoint n;
        float l;
        if (q.next < 0 || q.next == cur || !wp_line(q.next, &n) || n.branch != 1) break;
        l = sqrtf((n.x - q.x) * (n.x - q.x) + (n.z - q.z) * (n.z - q.z));
        if (l >= rest) {
            float f = l > 1.0e-3f ? rest / l : 0;
            o->aim[0] = q.x + f * (n.x - q.x);
            o->aim[1] = q.y + f * (n.y - q.y);
            o->aim[2] = q.z + f * (n.z - q.z);
            return 1;
        }
        rest -= l;
        cur = q.next;
        q = n;
    }
    o->aim[0] = q.x;
    o->aim[1] = q.y;
    o->aim[2] = q.z;
    return 1;
}

int ai_test_lane_trigger(float back, float gap, float pos[3], float *yaw, int *who) {
    TrackPoint p, n;
    float stall[3], sy, ds, dp;
    int s, w, i, k;
    s = lf_stall_point(stall, &sy);
    if (s < 0 || !g_lane_d) return 0;
    ds = lane_d(s);
    /* The lane point back metres before the stall's. */
    w = s;
    for (k = 0; k < 400 && w >= 0 && wp_line(w, &p) && lane_d(w) > ds - back; k++) {
        if (p.prev < 0 || p.prev == w || !wp_line(p.prev, &n) || n.branch != 1) break;
        w = p.prev;
    }
    if (w < 0 || !wp_line(w, &p) || p.next < 0 || !wp_line(p.next, &n)) return 0;
    dp = lane_d(w);
    if (!g_lf_said) {
        char line[200];
        size_t m;
        g_lf_said = 1;
        m = (size_t)snprintf(line, sizeof(line), "lanefollow: the player's stall's lane point %d at %.1f m along the lane, the placement's %d at %.1f m; stalls past it:", s, ds, w, dp);
        for (i = 0; i < g_count && m + 12 < sizeof(line); i++)
            if (lane_d(g_bot[i].stop_wp) > ds + 5.0f) m += (size_t)snprintf(line + m, sizeof(line) - m, " ai%d", i);
        if (g_reloc_len + m + 2 <= sizeof(g_reloc_buf)) {
            memcpy(g_reloc_buf + g_reloc_len, line, m);
            g_reloc_len += m;
            g_reloc_buf[g_reloc_len++] = 10;
            g_reloc_buf[g_reloc_len] = 0;
        }
    }
    for (i = 0; i < g_count; i++) {
        const Bot *b = &g_bot[i];
        TrackPoint bw;
        float d;
        int st = bot_stop_state(b), clear = 1;
        if (!b->car || (st != 1 && st != 2) || b->outbound || b->wp < 0 || !wp_line(b->wp, &bw)) continue;
        /* Going to a stall past the human's: it drives by his. */
        if (!(lane_d(b->stop_wp) > ds + 5.0f)) continue;
        if (bw.branch == 1) {
            AiLaneProbe bp;
            if (!ai_test_lane_probe(b->cgw, 0, &bp) || bp.wp < 0) continue;
            d = dp - (ds - bp.to_stall);
        } else {
            /* Still on the track: the lap distance to the point (the main loop's point the pit branch links to). */
            float L = lap_len();
            d = ro_wp_s(w) - b->ro_s;
            while (L > 1.0f && d < 0) d += L;
            while (L > 1.0f && d >= L) d -= L;
        }
        if (!(d <= gap && d > gap - 10.0f)) continue;
        /* No other car driving on the lane from it to 40 m past the point (a car standing at its stall is beside the
           lane). */
        for (k = 0; k < g_count && clear; k++) {
            const Bot *o = &g_bot[k];
            TrackPoint ow;
            float od;
            if (k == i || !o->car || o->state != ST_PIT || o->wp < 0 || !wp_line(o->wp, &ow) || ow.branch != 1) continue;
            od = lane_d(o->wp);
            if (od > lane_d(b->wp) && od < dp + 40.0f) clear = 0;
        }
        if (!clear) continue;
        pos[0] = p.x;
        pos[1] = p.y;
        pos[2] = p.z;
        *yaw = sim_atan2f(-(n.x - p.x), -(n.z - p.z));
        *who = i;
        return 1;
    }
    return 0;
}

void ai_test_lane_watch(int on) {
    g_lf_watch = on;
}

/* "lanefollow": each tick, every AI car on the pit branch within 60 m behind the human player along the lane (and 10 m
   ahead): its lane gap to him (place to place), the gap between the two boxes along its heading, the half widths' sum,
   both speeds, its pedals and ceilings, its walk's deceleration. Reads only. */
static void lf_journal(void) {
    AiLaneProbe me;
    float hv, hb;
    int i;
    float at[3];
    if (!g_lf_watch || g_pl_ai || !pl_place(at) || !g_hold || !ai_test_lane_probe(at, 0, &me) || me.wp < 0) return;
    /* The player's car is the live one again (the end of ai_tick). */
    hv = phys_speed();
    hb = phys_brake_input();
    for (i = 0; i < g_count; i++) {
        const Bot *b = &g_bot[i];
        AiLaneProbe it;
        TrackPoint bw;
        float g, fx, fz, along, across, box;
        char line[320];
        size_t n;
        if (!b->car || b->state == ST_GARAGE || b->wp < 0 || !wp_line(b->wp, &bw) || bw.branch != 1 || !ai_test_lane_probe(b->cgw, 0, &it) ||
            it.wp < 0)
            continue;
        g = it.to_stall - me.to_stall;
        if (g < -10.0f || g > 60.0f) continue;
        heading_fwd(b->yaw, &fx, &fz);
        along = (at[0] - b->cgw[0]) * fx + (at[2] - b->cgw[2]) * fz;
        across = (at[0] - b->cgw[0]) * fz - (at[2] - b->cgw[2]) * fx;
        box = along - 0.5f * (veh_of(b)->len + g_veh0.len);
        n = (size_t)snprintf(line, sizeof(line),
                             "lanefollow: t=%.3f ai%d lane_gap=%.2f along=%.2f across=%.2f box=%.2f wsum=%.2f v=%.2f hv=%.2f thr=%.2f brk=%.2f hbrk=%.2f capA=%.1f capB=%.1f st=%d ob=%d to_stall=%.1f h_to_stall=%.1f bdec=%.1f",
                             g_clock, i, g, along, across, box, 0.5f * (veh_of(b)->wid + g_veh0.wid), b->speed, hv, b->cmd.throttle, b->brake, hb, b->cap_a,
                             b->cap_b > 9999.0f ? 9999.0f : b->cap_b, b->state, b->outbound, it.to_stall, me.to_stall, b->b_dec);
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        if (g_reloc_len + n + 2 > sizeof(g_reloc_buf)) return;
        memcpy(g_reloc_buf + g_reloc_len, line, n);
        g_reloc_len += n;
        g_reloc_buf[g_reloc_len++] = '\n';
        g_reloc_buf[g_reloc_len] = 0;
    }
}

void ai_test_tyres(float w) {
    void *keep;
    int i, k;
    if (g_count <= 0 || !g_bytes) return;
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        if (!b->car) continue;
        phys_state_load(b->car);
        for (k = 0; k < 4; k++) phys_set_tyre_wear(k, w);
        phys_ai_tyres(b->tread, b->wg, b->warm, b->wpit);
        phys_state_save(b->car);
    }
    phys_state_load(keep);
    free(keep);
}

/* Test only ("aipart"): AI car index takes the damage of a hit of j N s at a car-space point (0: the front of its nose,
   (0, 0.3, -2)), pushed back, as a contact record's: its pieces within the radius may come off (spec_circuits 4.9). */
void ai_test_part(int index, float j, const float at[3], const float dir[3]) {
    static const float nose[3] = {0.0f, 0.3f, -2.0f}, back[3] = {0.0f, 0.0f, 1.0f};
    void *keep;
    Bot *b;
    if (index < 0 || index >= g_count || !g_bytes || !g_bot[index].car) return;
    b = &g_bot[index];
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    phys_state_load(b->car);
    phys_test_damage(j, at ? at : nose, dir ? dir : back);
    b->mech = phys_ai_mech(&b->dmg_x);
    phys_ai_mech_why(&b->mwhy);
    phys_state_save(b->car);
    phys_state_load(keep);
    free(keep);
}

void ai_test_hit(int index, float a) {
    void *keep;
    Bot *b;
    if (index < 0 || index >= g_count || !g_bytes || !g_bot[index].car) return;
    b = &g_bot[index];
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    phys_state_load(b->car);
    phys_test_ai_hit(a);
    b->mech = phys_ai_mech(&b->dmg_x);
    phys_state_save(b->car);
    phys_state_load(keep);
    free(keep);
}

int ai_count(void) {
    return g_count;
}

/* Laps added to the race ("Adding n lap(s) to avoid finishing under caution"): every planned stop still to come
   moves by the same number (spec_stands 1.8). */
void ai_add_laps(int n) {
    int i, k;
    for (i = 0; i < g_count; i++) {
        Bot *b = &g_bot[i];
        for (k = b->relay; k < 6; k++) b->plan_lap[k] += n;
    }
}

/* The rain light forced (sub_5960C0, spec_phares 3.4): an engine with SpeedLimiter, the car between the pit entry and
   the exit (the game's stop states 2 to 4: from the XPITIN trigger, sub_482890 -> sub_560290, to the exit; a car that
   left its garage has not crossed it), unless it stands under 1 m/s within 2 m of its garage. The safety car never
   crosses the lane's triggers: never (it is not one of these cars). */
int ai_rain_forced(int index) {
    const Bot *b;
    const AiVeh *v;
    TrackPoint p;
    int lane;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    v = veh_of(b);
    /* Past the exit's line the car is out of the lane (sub_560490: its stop state 0). */
    if (!b->car || !v || !v->limiter || !b->lane_entry || b->lane_out) return 0;
    lane = b->state == ST_PIT || b->state == ST_STOP || (b->state == ST_TRACK && b->wp >= 0 && wp_line(b->wp, &p) && p.branch != 0);
    if (!lane) return 0;
    if (b->speed < 1.0f) {
        float dx = b->pos[0] - b->home[0], dy = b->pos[1] - b->home[1], dz = b->pos[2] - b->home[2];
        if (dx * dx + dy * dy + dz * dz < 4.0f) return 0;
    }
    return 1;
}

/* In the pit lane (its garage, stall or a lane point, a grid slot of [ALTGRID] there too). */
int ai_in_lane(int index) {
    const Bot *b;
    TrackPoint p;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    if (b->state != ST_TRACK && b->state != ST_GRID) return 1;
    return b->wp >= 0 && wp_line(b->wp, &p) && p.branch != 0;
}

int ai_finish_status(int index) {
    const Bot *b;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    /* DNF once the retirement is recorded (retired 2); a car leaving the road to retire is still in the race. */
    if (b->retired == 2) return 2;
    if (b->dq) return 3;
    return b->finished ? 1 : 0;
}

void ai_result(int index, float *finish_t, int *dnf_why) {
    const Bot *b = (index >= 0 && index < g_count) ? &g_bot[index] : 0;
    if (finish_t) *finish_t = b && b->finished ? b->finish_t : 0;
    if (dnf_why) *dnf_why = b && b->retired == 2 ? b->dnf_why : 0;
}

/* The lap an AI car expects to drive (the port's reading for the simulated end of a session: the game's estimate,
   sub_46CA10, was not read): the main loop of its vehicle's waypoint speed profile, the speeds its driving aims at,
   divided by its running pace. 0 when the profile is not known. */
static float profile_lap(const Bot *b);
float ai_lap_estimate(int index) {
    const Bot *b;
    float t, pace;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    t = profile_lap(b);
    if (!(t > 0)) return 0;
    pace = b->pace_now > 0.05f ? b->pace_now : (b->pace > 0.05f ? b->pace : 1.0f);
    return t / pace;
}

/* The lap time of a car's vehicle profile (the time the game's +0xD8 gives the main loop, flt_74B658 after sub_41F0F0):
   from the first point of the main line round to it, each segment's 3-D length over the mean of its two points' speeds.
   0 when the profile is not known. */
static float profile_lap(const Bot *b) {
    const AiVeh *v;
    int n = g_geo_n, start = -1, cur, guard = 0;
    float t = 0;
    if (!g_len3) return 0;
    v = veh_of(b);
    if (!v->lim || v->lim_n != n) return 0;
    for (cur = 0; cur < n && start < 0; cur++) {
        TrackPoint p;
        if (wp_line(cur, &p) && p.branch == 0) start = cur;
    }
    if (start < 0) return 0;
    cur = start;
    do {
        TrackPoint p;
        float v0, v1;
        if (!wp_line(cur, &p) || p.next < 0 || p.next >= n) return 0;
        v0 = sim_fmaxf(v->lim[cur], 1.0f);
        v1 = sim_fmaxf(v->lim[p.next], 1.0f);
        t += g_len3[cur] * 2.0f / (v0 + v1);
        cur = p.next;
    } while (cur != start && ++guard < n);
    if (cur != start) return 0;
    return t;
}

/* A car's maximum power over its mass at the last build of its tables (the vehicle's +14332): an AI car's own tables;
   the player's (index -1) those the game builds for him when he takes the track (sub_59D750), or his car's own under
   Toggle AI Control when they are newer. 0 when none was built. */
float ai_power_weight(int index) {
    if (index == -1) {
        const PerfT *t = &g_bh_perf;
        if (g_bot && g_bot[PL_ID].perf.ok && (!t->ok || g_bot[PL_ID].perf.ver > t->ver)) t = &g_bot[PL_ID].perf;
        return t->ok ? t->pw : 0;
    }
    if (index < 0 || index >= g_count) return 0;
    /* Before its own first build (5.5 s into the session), the tables its vehicle was given at the load (sub_5A71A0). */
    if (g_bot[index].perf.ok) return g_bot[index].perf.pw;
    return veh_of(&g_bot[index])->perf.ok ? veh_of(&g_bot[index])->perf.pw : 0;
}

int ai_sim_get(int index, AiSim *o) {
    const Bot *b;
    if (!o || index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    memset(o, 0, sizeof(*o));
    o->laps = b->laps;
    o->best = b->best;
    o->last = b->last_lap;
    o->status = bot_status(b);
    o->finish_t = b->finished ? b->finish_t : 0;
    o->dnf_why = b->dnf_why;
    o->lap_start = b->lap_open && b->state != ST_GARAGE ? g_stamp[index] : -1.0f;
    o->crash = b->crash;
    o->done_laps = b->done_laps;
    o->fuel = veh_of(b)->cap > 0 ? b->fuel / veh_of(b)->cap : 0;
    o->wheels_off = b->wheels_off;
    o->mech = b->mech;
    o->booted = b->booted;
    /* The game's simulation (sub_470760, sub_428730, sub_422C30): its talent Speed (+0x589C), 1.05 x its vehicle
       profile's lap, the lap of its current planned stop (the last outing's end of a practice). */
    o->skill = b->skill;
    o->base = 1.05f * profile_lap(b);
    o->plan_lap = b->plan_lap[b->relay > 0 && b->relay < 6 ? b->relay - 1 : 0];
    return 1;
}

/* The end of the session simulated (race.c): laps, best and last lap, the flag or the retirement; the car is put back
   in its garage and stays there. */
void ai_sim_set(int index, const AiSim *s) {
    Bot *b;
    if (!s || index < 0 || index >= g_count) return;
    b = &g_bot[index];
    b->laps = s->laps;
    b->best = s->best;
    b->last_lap = s->last;
    if (s->status == 1 && !g_race.race) {
        /* Outside a race the simulation's end finishes every car still running (sub_46CC50): its results' "Finished
           Normally". */
        b->sess_done = 1;
    } else if (s->status == 1 && !b->finished) {
        b->finished = 2;
        b->finish_t = s->finish_t;
    } else if (s->status == 2 && !b->retired) {
        b->retired = 2;
        b->dnf_why = s->dnf_why;
    }
    b->done = 1;
    b->lap_open = 0;
    b->want_pit = b->to_box = 0;
    if (b->state != ST_GARAGE && b->car && g_bytes) {
        void *keep = xmalloc((size_t)g_bytes);
        phys_state_save(keep);
        phys_state_load(b->car);
        park_home(b, 0);
        phys_state_save(b->car);
        phys_state_load(keep);
        free(keep);
    }
    b->state = ST_GARAGE;
}

void ai_set_watch(int index) {
    if (index != g_watched) g_watch_tyre.on = 0;
    g_watched = index;
}

int ai_sound(int index, AiSound *o) {
    Bot *b;
    const AiVeh *v;
    if (index < 0 || index >= g_count || !o) return 0;
    b = &g_bot[index];
    o->hit_j = b->hit_j;
    o->hit_surface = b->hit_surf;
    memcpy(o->hit_pt, b->hit_pt, sizeof(o->hit_pt));
    b->hit_j = 0;
    o->scrape = b->state != ST_GARAGE ? b->scr_vol : 0;
    o->scrape_pitch = b->scr_pitch;
    memcpy(o->scrape_pt, b->scr_pt, sizeof(o->scrape_pt));
    v = veh_of(b);
    o->present = b->state != ST_GARAGE;
    o->gear = b->gear;
    o->rpm = b->rpm;
    o->throttle = b->thr_out;
    o->idle_rpm = v->idle;
    o->rev_limit = v->rev;
    o->shaft_rpm = b->snd_shaft;
    o->torque = b->snd_torque;
    o->speed_frac = b->snd_frac;
    o->veh_file = b->veh_file;
    return 1;
}

int ai_tyre_sound(int index, float g[4], float fmax[4], float vc[4], int roll[4], int skid[4]) {
    if (index < 0 || index != g_watched || !g_watch_tyre.on) return 0;
    memcpy(g, g_watch_tyre.g, sizeof(g_watch_tyre.g));
    memcpy(fmax, g_watch_tyre.fmax, sizeof(g_watch_tyre.fmax));
    memcpy(vc, g_watch_tyre.vc, sizeof(g_watch_tyre.vc));
    memcpy(roll, g_watch_tyre.roll, sizeof(g_watch_tyre.roll));
    memcpy(skid, g_watch_tyre.skid, sizeof(g_watch_tyre.skid));
    return 1;
}

int ai_ffb_wheels(int index, float omega[4], int contact[2], int surface[4]) {
    if (index < 0 || index != g_watched || !g_watch_tyre.on) return 0;
    memcpy(omega, g_watch_tyre.omega, sizeof(g_watch_tyre.omega));
    memcpy(contact, g_watch_tyre.contact, sizeof(g_watch_tyre.contact));
    memcpy(surface, g_watch_tyre.surface, sizeof(g_watch_tyre.surface));
    return 1;
}

int ai_replay_upgrade_code(int index, unsigned char *code) {
    if (index < 0 || index >= g_count || !g_bot[index].up_has) return 0;
    memcpy(code, g_bot[index].up_code, 8);
    return 1;
}

/* /setmass on a field car (sub_526630 on every machine): its car's penalty mass, the player's own state kept. */
void ai_set_ballast(int index, float kg) {
    Bot *b;
    void *keep;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    if (!b->car) return;
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    phys_state_load(b->car);
    phys_set_ballast(kg, 0);
    phys_state_save(b->car);
    phys_state_load(keep);
    free(keep);
}

/* The same on the AI's copy of the player's car while the AI drives it (the tick's live car, g_bot[PL_ID].car). */
void ai_player_ballast(float kg) {
    void *keep;
    Bot *b = &g_bot[PL_ID];
    if (!g_bot || !b->car) return;
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    phys_state_load(b->car);
    phys_set_ballast(kg, 0);
    phys_state_save(b->car);
    phys_state_load(keep);
    free(keep);
}

float ai_ballast(int index) {
    void *keep;
    float kg;
    if (index < 0 || index >= g_count || !g_bot[index].car) return 0.0f;
    keep = xmalloc((size_t)g_bytes);
    phys_state_save(keep);
    phys_state_load(g_bot[index].car);
    kg = phys_ballast();
    phys_state_load(keep);
    free(keep);
    return kg;
}

int ai_upgrade_code(int index, unsigned char *code) {
    memset(code, 0, 8);
    if (index < 0 || index >= g_count || !g_bot[index].car) return 0;
    return phys_def_upgrade_code(phys_state_def(g_bot[index].car), code);
}

int ai_dash(int index, AiDash *d) {
    const Bot *b;
    if (index < 0 || index >= g_count || !d) return 0;
    b = &g_bot[index];
    memset(d, 0, sizeof(*d));
    d->rpm = b->rpm;
    d->gear = b->gear;
    d->throttle = b->thr_out;
    d->brake = b->brake;
    d->speed = b->speed;
    d->fuel = b->fuel;
    d->laps = b->laps;
    d->last_lap = b->last_lap;
    d->lap_start = b->lap_open ? g_stamp[index] : -1.0f;
    d->water_c = b->water_c;
    d->oil_c = b->oil_c;
    d->oil_kpa = b->oil_kpa;
    d->fuel_kpa = b->fuel_kpa;
    d->steer = b->steer;
    d->pit = b->want_pit || b->state == ST_PIT || b->state == ST_STOP;
    {
        const AiVeh *v = veh_of(b);
        d->idle_rpm = v->idle;
        d->rev_limit = v->rev;
        d->up_rpm = v->up;
        d->rev_logic = v->rev_logic;
        d->downshift_delay = v->down_delay;
        d->mass = v->perf.m;
    }
    str_copy(d->veh_file, sizeof(d->veh_file), b->veh_file);
    return 1;
}

/* A car's caution status (the game's +15604 of its score): 10 in the queue, 9 green given and line not crossed, 0
   racing. The HUD's yellow of a watched car reads it (sub_4B60D0). */
int ai_caution_status(int index) {
    return index >= 0 && index < g_count ? g_bot[index].ystat : 0;
}

void ai_pose(int index, float pos[3], float rot[9]) {
    if (index < 0 || index >= g_count) return;
    pose_now(&g_bot[index], pos, rot);
}

void ai_point(int index, float out[3]) {
    const Bot *b = index == -1 ? &g_bot[PL_ID] : (index >= 0 && index < g_count ? &g_bot[index] : 0);
    float pos[3], rot[9];
    const float *l;
    int k;
    if (!b) return;
    pose_now(b, pos, rot);
    l = veh_of(b)->cg;
    for (k = 0; k < 3; k++) out[k] = pos[k] + rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
}

void ai_timing(int index, int *laps, float *best, float *progress, float *speed) {
    const Bot *b;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    if (laps) *laps = b->laps;
    if (best) *best = b->best;
    if (progress) *progress = b->fprog;
    if (speed) *speed = b->speed;
}

/* Where a car stands for the order (spec_classement): timing sector, lap-open mark (1 outside a race), lap distance cut
   on the line, scoring distance, grid slot. A retired car keeps the sector and the distance it had. */
int ai_score(int index, AiScore *o) {
    const Bot *b;
    if (!o) return 0;
    memset(o, 0, sizeof(*o));
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    o->tsec = b->stsec;
    o->mark = g_race.race ? b->mark : 1;
    o->dist = b->fprog;
    o->hold = b->sdist;
    o->grid = b->grid;
    return 1;
}

/* The same for the player at pos, with the timing sector and the mark their ticks keep. */
int ai_player_score(const float pos[3], AiScore *o) {
    int w, sec;
    float s;
    if (!o) return 0;
    memset(o, 0, sizeof(*o));
    o->tsec = g_fpl.tsec;
    o->mark = g_race.race ? g_fpl.mark : 1;
    if (!pos || (w = nearest_branch(pos[0], pos[2], -1)) < 0) return 0;
    s = lap_s(w, pos, &sec);
    o->dist = s_cut(s, o->tsec, sec);
    o->hold = s_hold(s, o->tsec, sec);
    return 1;
}

void ai_best_splits(int index, float out[3]) {
    const Bot *b;
    out[0] = out[1] = out[2] = 0;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    out[0] = b->best > 0 ? b->best : 0;
    out[1] = b->best > 0 ? b->best_split[0] : 0;
    out[2] = b->best > 0 ? b->best_split[1] : 0;
}

void ai_lap_splits(int index, float now[2], float *prev_best) {
    const Bot *b;
    now[0] = now[1] = 0;
    *prev_best = 0;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    now[0] = b->cur_split[0];
    now[1] = b->cur_split[1];
    *prev_best = b->prev_best;
}

float ai_player_fuel_k(void) {
    return g_veh0.k;
}

float ai_wheel_roll(int index) {
    if (index < 0 || index >= g_count) return 0;
    return g_bot[index].roll;
}

float ai_steer(int index) {
    if (index < 0 || index >= g_count) return 0;
    return g_bot[index].steer;
}

/* ---------- Toggle AI Control: the player's car driven by the AI (spec_controle_ia) ---------- */

/* What the player's car takes from the formation's files and the caution's queue, where it is the FORM_PLAYER entity
   (g_fpl): its file, rank, the car it follows, its position along them; its timing sector. */
static void pl_sync(Bot *b, float clock) {
    (void)clock;
    if (g_fpl.on || g_files_load) {
        b->ffile = g_fpl.file;
        b->frank = g_fpl.rank;
        b->follow = g_fpl.follow;
        b->flaps = g_fpl.flaps;
        b->fprog = g_fpl.prog;
        b->fx = g_fpl.x;
    }
    b->tsec = g_fpl.tsec;
    b->sec1 = g_fpl.sec1;
    b->ystat = g_pl_ystat;
    /* Its formation's state comes from its reset (pl_reset, sub_427E40: 17 or 25 with its slot aimed, in the phases 1
       and 3) or, waiting on its slot in the formation's phase, from the state 0 (20, then 17 or 24, below in ai_tick);
       a car racing there (6: the pit exit's line turned its 25 into a 6, sub_4292C0) stays so. Until 21 November 2026
       the port put any car of the formation's phase without one back into 24 or 17 here. */
    b->yq = !g_form && g_fpl.on && b->state == ST_TRACK;
    if (b->yq && !b->yel) b->yel = b->ffile == 1 ? 21 : 22;
    /* Out of the files: as the field's cars, mode 21 or 22 ends at the restart's green (6); with no caution (0) it goes
       to mode 7 at this tick (yel_drive), and 14 keeps to the lane (yel_change). */
    if (!b->yq && (((b->yel == 21 || b->yel == 22) && g_yel.state != 0) || (b->yel == 14 && g_yel.state == 6))) b->yel = 0;
    if (g_pl_prologue) {
        /* The transition from the human, at the AI's first tick (sub_4318C0's prologue, spec_steer 3.9, spec_tick 4.5):
           line 8; no imposed latitude; the lateral offset once the aim of the tick is known (pl_prologue_offset). */
        g_pl_prologue = 0;
        b->line = 8;
        b->force_on = 0;
        b->pro_o1 = 1;
    }
}

/* The prologue's lateral offset (sub_4318C0 at 0x431960): the latitude of the velocity line at the aimed waypoint (the
   reachable range's t_v, 0x5730) less the line's there, dropped if it would take the aim farther from the car's own
   latitude (the step's, 0x5744) than the line is. Until 19 November 2026 (evening) the port took the car's latitude,
   measured from its origin, for t_v. */
static void pl_prologue_offset(Bot *b) {
    TrackPoint pc;
    b->pro_o1 = 0;
    if (!b->aim_ok || !wp_line(b->aim_wp, &pc)) return;
    {
        float l = b->lam_car_e, d = b->t_vel - line_lat(&pc, 8);
        b->off1 = fabsf(l - d) > fabsf(l) ? 0 : d;
    }
}

/* The pole side of the grid (as ai_form_begin finds it): where the fourth slot's column lies from the pole's. */
static int pole_side_now(void) {
    float g0[3], g2[3], g3[3], yaw;
    if (track_grid(0, g0, &yaw) && track_grid(2, g2, &yaw) && track_grid(3, g3, &yaw))
        return (g0[0] - g2[0]) * (g3[2] - g2[2]) - (g3[0] - g2[0]) * (g0[2] - g2[2]) < 0;
    return 0;
}

/* The bot of the player's car, made at the first switch of a session: the player's vehicle and model, their pit, stall
   and garage, the talent of the player's name (spec 4.2), no plan (it pits for fuel or the end only, spec 4.4), no
   preferred line (spec 4.3). */
static void pl_bot_make(Bot *b) {
    float yaw;
    int pit = g_pl_pit >= 0 ? g_pl_pit : 0;
    bot_wipe(b);
    g_pl_phase = -1;
    apps_driver(b->name, sizeof(b->name), b->team_name, sizeof(b->team_name), b->cls, sizeof(b->cls));
    b->veh = 0;
    b->body = 0;
    b->slot = 0;
    b->front_z = spin_front_z(0);
    b->team = g_pl_pit;
    if (!track_pit(pit, b->stall, &b->stall_yaw)) memcpy(b->stall, b->pos, sizeof(b->stall));
    if (!(g_pl_pit >= 0 && track_garage(g_pl_pit, g_pl_spot >= 0 ? g_pl_spot : 0, b->home, &yaw)) && !track_garage(0, 0, b->home, &yaw)) {
        memcpy(b->home, b->stall, sizeof(b->home));
        yaw = b->stall_yaw;
    }
    b->home_yaw = yaw;
    stall_wp(b);
    b->grid = g_race.player_grid >= 0 ? g_race.player_grid + 1 : 0;
    b->fline = parity_line(b->grid, pole_side_now());
    /* Its grid slot's waypoint (a formation stop's aim) and the placement's file law output (sub_4304B0: 99,999.9, no
       boost): the AI object of the player's car is placed with every car. */
    b->slot_wp = slot_wp_of(b, &b->slot_stub, b->slot_pos);
    b->fout = 99999.9f;
    b->fboost = 0;
    b->plan_ready = 1;
    b->plan_n = 0;
    b->pref = 8;
    b->pref_next = 1.0e30f;
    b->draft = -1;
    b->thr_cap = 1.0f;
    b->perf.ok = 0;
    b->perf_ref = 0;
    talent_player(b);
}

/* The state a reset of the AI gives from the session's phase (sub_427E40, spec_tick 3.6): 0 in the phases 0, 2 and 4
   (the car waits where it stands: the port's ST_GRID for the player's car, in its garage or anywhere); the formation's
   17 (a rolling start) or 25 (a formation, then a standing start) in the phases 1 and 3, the car's own state with a
   standing start; 6 (it races) in the phases 5, 7 and 8; 21 (the caution's queue) in the phase 6. */
enum { PH_WAIT, PH_RACE, PH_FORM, PH_QUEUE, PH_KEEP };

static int phase_state(void) {
    switch (g_race.phase) {
    case 0:
    case 2:
    case 4:
        return PH_WAIT;
    case 1:
    case 3:
        return g_race.form_type == 1 || g_race.form_type == 2 ? PH_FORM : PH_KEEP;
    case 5:
    case 7:
    case 8:
        return PH_RACE;
    case 6:
        return PH_QUEUE;
    default:
        return PH_KEEP;
    }
}

/* The player's service under way at its stall goes on under the AI (pl_reset at the stall: the game's state 2, which holds
   the car, brake 1, sub_430FC0, while the pit object's service runs on as it began, sub_563220, whatever drives the car;
   spec_controle_ia 19): the AI's stop takes the service's own times (its start, its release with the crew's minimum
   stop, its jacks' tyre lines and time, the minimum stop's holds, the fuel's flow), not drawn again; its tyres and its
   repair put on the AI's car now (service_start: the game sets them at the service's start, sub_560670); no new stop
   is counted (race.c's pit object counts and ends it). At the release the car leaves as after its own stop (in a race
   the way out once the exit is allowed; outside a race its garage, sub_427AC0 then event 6, its relay used). The car
   is live (ai_player_take). */
static void pl_serve_on(Bot *b, const AiPlayerService *s, float clock) {
    int w;
    b->state = ST_STOP;
    b->speed = 0;
    b->to_box = 0;
    b->want_pit = 0;
    b->leaving = 0;
    b->stall_d = 0;
    b->branch = 1;
    b->wp = near_on(b->pos, 1);
    if (b->wp < 0) b->wp = nearest_branch(b->pos[0], b->pos[2], 1);
    b->svc_kept = 1;
    b->svc_lines = s->lines;
    b->svc_t0 = s->t0;
    b->stop_until = s->until;
    b->svc_tyres = s->tyres;
    b->svc_jacks = 1;
    b->svc_mask = b->crew_mask = s->mask;
    b->svc_repair = s->repair;
    for (w = 0; w < 4; w++) {
        b->svc_hold[w] = s->hold[w];
        b->svc_down0[w] = s->down0[w];
        b->svc_lifted[w] = s->lifted[w];
    }
    b->svc_flow = s->flow;
    b->svc_from = s->from;
    b->svc_flow_t0 = s->flow_t0;
    b->fuel_target = s->to;
    b->svc_be = b->svc_bp = b->svc_bd = 0;
    /* the stop's end as after the AI's own (begin_stop; sub_427AC0 at the release): its laps then, its relay used */
    b->n0 = b->laps;
    if (!g_race.race) {
        int ends = b->relay < 6 && b->plan_end[b->relay];
        b->relay++;
        if (!ends || g_race.player_status != 0 || b->relay > b->plan_n || (g_race.qualifying && session_laps() <= b->laps + 2)) b->done = 1;
        b->need_fuel = 1;
        b->need_service = 1;
        b->garage_until = clock + 180.0f;
        b->garage_test = 0;
    } else if (b->relay < b->plan_n) {
        b->relay++;
    }
    if (b->car) {
        service_start(b);
        phys_state_save(b->car);
    }
}

/* The AI's reset of the car (sub_42D560(-1); spec_controle_ia 3.1 point 4, spec_tick 3.6), when it takes the car and,
   for a car waiting (state 0) outside a race, at the session's green (sub_430FC0): its state from the session's phase
   first (phase_state); then in the lane, its point R (sub_595520) within 1.75 m of its stall's mark (3D, sub_482E30)
   with the stop under way (the pit object's state neither 0 nor 4): held there to be served (2: the service under way
   goes on, pl_serve_on; asked or coming in, it stops there and its stop begins), and no more of the reset (no line
   lock drawn); its R within GarageDepth of its garage's spot (sub_482E80), a racing state drives out of it (11:
   straight out, then the lane), elsewhere in the lane it goes on through the lane (9); waiting, it stays where it is,
   brake on, until the session's green (in its garage before a session's start: it does not go out under the exit's
   red light); on the track it races, waits for the green, or runs the formation's or the caution's mode; no aimed
   waypoint, nothing imposed, the line 8 at once with no fade and no start lane, the offsets dropped, a line lock of
   5 + 0.1 U{0..29} s, the steering centred. Until 18 November 2026 the port took the car out of its garage whatever
   the phase: before a session's green it drove out under the exit's red light (a race's reconnaissance: disqualified
   at the exit in the game). Until 26 November 2026 it measured the car's origin, 2.3 m behind R, against the stall:
   the car handed to the AI during its service drove off its stall. */
static void pl_reset(Bot *b, int pit_state, int approach, const AiPlayerService *svc, double clock) {
    float gd = dist3(b->ref, b->home), sd = dist3(b->ref, b->stall);
    int lane = pits_at(b->pos), w, ps = phase_state(), at_stall = lane && pit_state != 0 && pit_state != 4 && sd <= 1.75f;
    /* With a standing start the phases 1 and 3 keep the car's state: 0 since the car was last placed (sub_4304B0, every
       placement), the port's other states as their game's (6 racing, 9 or 11 in the lane, 13 in the garage). */
    if (ps == PH_KEEP) ps = b->state == ST_GRID ? PH_WAIT : b->state == ST_GARAGE ? PH_KEEP : PH_RACE;
    b->rec = REC_NONE;
    b->recovering = 0;
    b->leaving = 0;
    b->exit_phase = 0;
    b->force_on = 0;
    b->stall_brake = 0;
    b->want_pit = 0;
    b->to_box = 0;
    b->lat_set = 0;
    b->aim_ok = 0;
    b->pass_w0 = -1;
    b->hist_on = 0;
    b->brake = 1.0f;
    b->steer = 0;
    b->lo_b = -100.0f;
    b->hi_b = 100.0f;
    b->wob_rho = 0;
    b->off1 = b->off2 = 0;
    b->start_off = 0;
    b->fade_w = 0;
    /* The game's reset ends with the grid's parity line (sub_42D560 -> sub_4286F0, 7 or 9 with several driving lines),
       Toggle AI Control then sets 8 (sub_47F710); the reset at the green does not. The player's grid number outside a
       race (+0x3D18, set at the session's start, sub_470B20) is not read: the port keeps 8 (spec_garage 9.6). */
    b->line = 8;
    b->sigma = 0;
    b->draft = -1;
    /* (held at its stall the game's reset ends there, before its line lock's draw and the grace below) */
    if (!at_stall) {
        /* The slow-car tests' last good instant (+0x57E4) the session's double + 5 s (sub_42D560): the car posts no
           slow-car mark (the clock's copy less it over 1 s, sub_425CC0 at 0x426CF3; the human car's 3 s at 0x4260CF)
           in the 6 s after the reset unless it points off the track, and is healthy again at once in a recovery
           (under 0.5 s, sub_42D260). Until 27 November 2026 the port kept the instant of its last fast tick. */
        b->ok_t = (float)(clock + 5.0);
        b->line_lock = (float)clock + 5.0f + 0.1f * (float)(game_rand() % 30);
    }
    b->place_t = clock;
    b->form = 0;
    b->keep_file = 0;
    /* The formation's phase state (sub_427E40, phases 1 and 3): before a standing start the grid slot is aimed at
       (0x57BC, the slot of grid + pitlanes, approach 40 m), whatever comes next; nothing else of the formation is set
       (the file law's output and boost stay as the last placement left them, sub_42D560 with -1). */
    if (ps == PH_FORM && g_race.form_type == 1) {
        b->slot_armed = b->slot_wp >= 0;
        b->slot_in = 0;
    }
    if (at_stall && svc && pit_state == 3) {
        /* At its stall during its service: held there, the service going on (state 2), whatever the phase. */
        b->lane_out = 0;
        b->lane_entry = 1;
        b->outbound = 0;
        pl_serve_on(b, svc, clock);
        return;
    } else if (at_stall) {
        /* At its stall, the stop asked or coming in: stopped there and served (state 2), whatever the phase; past the
           XPITIN line. */
        b->state = ST_PIT;
        b->lane_out = 0;
        b->lane_entry = 1;
        b->branch = 1;
        b->wp = near_on(b->pos, 1);
        b->outbound = 0;
    } else if (lane && ps == PH_RACE && g_garage_depth > 0 && gd < g_garage_depth) {
        /* In its garage: out, straight along its garage's heading for GarageDepth, then the lane (state 11). */
        int br;
        b->state = ST_PIT;
        b->lane_out = 0;
        b->lane_entry = 0;
        b->outbound = 1;
        b->leaving = 1;
        br = 1;
        w = lane_join(b, &br);
        b->branch = w >= 0 ? br : 1;
        b->wp = w >= 0 ? w : near_on(b->pos, 1);
    } else if (lane && ps == PH_KEEP) {
        /* Waiting in its garage for its way out (13, after a stop outside a race): it stays so. */
        b->branch = 1;
        b->wp = near_on(b->pos, 1);
    } else if (lane) {
        /* In the lane: on through it (state 9); waiting (0), where it stands; the formation's or the caution's mode (17,
           25, 21) without the lane's limit, as on the track. With its approach flag (the lane's entry line crossed,
           sub_4292C0 event 4, which the reset leaves) and its stop asked or coming in (the pit object's state 1 or 2),
           the 9 approaches its stall (sub_429D50): it stops there and is served. (The same flag after the stop, the pit
           object's state 4, would stop the car at its stall again and put it back on it before it leaves, sub_430FC0:
           read, not seen in the game, not ported: it goes on through the lane.) */
        b->state = ps == PH_RACE ? ST_PIT : ps == PH_WAIT ? ST_GRID : ST_TRACK;
        b->lane_out = 0;
        b->branch = 1;
        b->wp = near_on(b->pos, 1);
        b->outbound = 1;
        if (ps == PH_RACE && approach && (pit_state == 1 || pit_state == 2) && b->stop_wp >= 0) {
            b->outbound = 0;
            b->lane_entry = 1;
        }
    } else {
        /* On the track: racing, waiting (wherever it stands: on its grid slot before a race's start), or the
           formation's or the caution's mode. */
        b->branch = 0;
        b->wp = near_on(b->pos, 0);
        b->state = ps == PH_WAIT ? ST_GRID : ST_TRACK;
    }
    if (b->wp < 0) b->wp = nearest_branch(b->pos[0], b->pos[2], b->branch);
    /* The formation's states 17 (a rolling start) and 25 (a formation, then a standing start), in the garage, the lane
       or on the track: the parity line, no lateral offset, the file law (the controller, b->form). In the
       reconnaissance (phase 1) the files are those of the loading (ai_files_load). */
    if (ps == PH_FORM && b->state == ST_TRACK) b->form = g_race.form_type == 2 ? 17 : 25;
}

/* The car's type changed to the AI's without a reset of its AI (sub_59F670 alone: the getting in with AI Controls
   Driver, sub_480D90; the finish with No AI Control 0, sub_4BD950; the classification's end, sub_51BF50). In a session
   under way the type change refreshes the car's waypoint (sub_593F50) and calls sub_427C00: the imposed latitude 0 and,
   from the state 0 every placement leaves (sub_4304B0), the race's 6, where the car stands: in its garage or the pit lane
   too (no way out of the garage, no lane limit: it does not wait for the session's green; outside a race the exit's red
   light fines only a human, sub_467030). A state the AI had kept stays. */
static void pl_type_ai(Bot *b, float clock) {
    int lane = pits_at(b->pos);
    b->force_on = 0;
    if (b->state == ST_GRID) {
        /* The placement's values (sub_4304B0): the line 8, the offsets and the lateral bounds, nothing aimed. */
        b->state = ST_TRACK;
        b->branch = lane ? 1 : 0;
        b->rec = REC_NONE;
        b->recovering = 0;
        b->leaving = 0;
        b->exit_phase = 0;
        b->stall_brake = 0;
        b->want_pit = 0;
        b->to_box = 0;
        b->lane_out = 0;
        b->outbound = 1;
        b->lat_set = 0;
        b->aim_ok = 0;
        b->pass_w0 = -1;
        b->hist_on = 0;
        b->brake = 1.0f;
        b->steer = 0;
        b->lo_b = -100.0f;
        b->hi_b = 100.0f;
        b->off1 = b->off2 = 0;
        b->start_off = 0;
        b->fade_w = 0;
        b->line = 8;
        b->form = 0;
        b->keep_file = 0;
        b->place_t = clock;
    }
    b->wp = near_on(b->pos, b->branch);
    if (b->wp < 0) b->wp = nearest_branch(b->pos[0], b->pos[2], b->branch);
}

int ai_player_take(int pit_state, int approach, const AiPlayerService *svc, double clock, int reset) {
    Bot *b = &g_bot[PL_ID];
    if (g_pl_ai || !g_hold || !g_bytes || !g_veh0.on) return 0;
    if (!phys_player_to_ai(g_tick_acc, g_veh0.even, g_veh0.spring, g_veh0.damp)) return 0;
    if (!b->car) {
        pl_bot_make(b);
        b->car = xmalloc((size_t)g_bytes);
    }
    phys_state_save(b->car);
    /* The compound it runs on (the setup's, or the one its crew mounted), for the port's weather tyres. */
    b->compound = phys_wheel_compound(0);
    b->wx_back = -1;
    b->wx_asked = 0;
    b->wline = -1.0f;
    pull_car(b);
    memcpy(b->tpos, b->pos, sizeof(b->tpos));
    memcpy(b->trot, b->rot, sizeof(b->trot));
    memcpy(b->prev, b->pos, sizeof(b->prev));
    b->prev_valid = 1;
    b->retired = 0;
    b->svc_kept = 0;
    if (reset) pl_reset(b, pit_state, approach, svc, clock);
    else pl_type_ai(b, clock);
    /* The transition from the human at the AI's first tick (the type changed: sub_4318C0's prologue, pl_sync). */
    g_pl_prologue = 1;
    g_pl_ai = 1;
    return 1;
}

int ai_player_serving(void) {
    const Bot *b = &g_bot[PL_ID];
    return g_pl_ai && b->state == ST_STOP && b->svc_kept;
}

/* The getting in of a car the AI drives (sub_4BC3B0 -> sub_595480 with 0, the vehicle of the AI's type): its starter
   armed, in its copy; the loaded car stays that copy. */
void ai_player_starter(void) {
    Bot *b = &g_bot[PL_ID];
    if (!g_pl_ai || !b->car) return;
    phys_state_load(b->car);
    phys_ai_starter_arm();
    phys_state_save(b->car);
}

/* The car the AI drives placed for a race's start (the phase's change, sub_464AE0 -> sub_47FA60): put as the AI's car
   (sub_59C540 on the object: its engine running) onto its grid slot, stopped, waiting for the green (sub_4304B0: state
   0). The loaded car stays its copy. */
int ai_player_to_slot(void) {
    Bot *b = &g_bot[PL_ID];
    if (!g_pl_ai || !b->car || b->grid <= 0) return 0;
    put_on_slot(b);
    b->form = 0;
    b->form_done = 0;
    b->force_on = 0;
    /* The placement's AI (sub_4304B0): no slot aimed, the file law's output 99,999.9, no boost; the record's byte goes
       with the formation's (sec1). */
    b->slot_armed = 0;
    b->fout = 99999.9f;
    b->fboost = 0;
    g_fpl.sec1 = 0;
    b->sec1 = 0;
    b->state = ST_GRID;
    b->speed = 0;
    opp_place_reset(b);
    return 1;
}

int ai_player_give(int *limiter, float *service_left) {
    Bot *b = &g_bot[PL_ID];
    int lim = 0;
    float left = 0;
    if (!g_pl_ai) return 0;
    /* Its limiter as it hands over (sub_5960C0): on in the lane for its stall, at it or leaving it, unless stopped
       within 2 m of its place. Served at its stall: what the crew does is done now, the brakes held for the rest of
       its time (spec 3.2 points 1, 8). */
    if ((b->state == ST_PIT || b->state == ST_STOP) && pit_limited(b)) {
        float sx = b->pos[0] - b->stall[0], sz = b->pos[2] - b->stall[2];
        lim = !(b->speed < 1.0f && sx * sx + sz * sz < 4.0f);
    }
    if (b->state == ST_STOP || b->need_fuel || b->need_service) {
        /* Also a service done before the car was put in its garage outside a race, owed to its next step there
           (begin_stop, serve_home): the player gets the car as the crew left it. */
        int stop = b->state == ST_STOP;
        if (stop) {
            left = b->stop_until - g_clock;
            if (left < 0) left = 0;
        }
        phys_state_load(b->car);
        /* At its stall the tank is what the flow has put in so far: the rest flows on, the player's side (race.c),
           as the game's service goes on whatever the type (sub_563220). */
        if (stop ? !b->svc_flow : b->need_fuel) phys_set_fuel(b->fuel_target > 0 ? b->fuel_target : g_veh0.cap);
        /* The tyres and the repair: done at the service's start (service_start). */
        if (b->svc_jacks) {
            static const float down[4] = {0, 0, 0, 0};
            phys_ai_jacks(down);
        }
        b->svc_mask = b->svc_repair = b->svc_jacks = 0;
        b->need_fuel = b->need_service = 0;
        if (stop) {
            b->state = ST_PIT;
            b->lane_out = 0;
            b->outbound = 1;
        }
    }
    if (!phys_player_from_ai(g_tick_acc)) return 0;
    g_pl_ai = 0;
    b->svc_kept = 0;
    b->cmd_on = 0;
    if (limiter) *limiter = lim;
    if (service_left) *service_left = left;
    return 1;
}

int ai_player_driven(void) {
    return g_pl_ai;
}

/* The bot leaves the car (a new session, the car placed again): made again at its next switch. */
void ai_player_session(void) {
    g_pl_ai = 0;
    g_pl_prologue = 0;
    /* Placed again (sub_47FA60 -> sub_4304B0 for every car): its AI's state 0, which a reset in the phases 1 and 3 of a
       standing start keeps (phase_state). */
    g_bot[PL_ID].state = ST_GRID;
    g_bot[PL_ID].form = 0;
    g_bot[PL_ID].slot_armed = 0;
    opp_place_reset(&g_bot[PL_ID]);
    g_bot[PL_ID].fout = 99999.9f;
    g_bot[PL_ID].fboost = 0;
    g_pl_stops = 0;
    g_pl_home = 0;
    g_pl_fuel_to = -1.0f;
    g_pl_mask = g_pl_repair = 0;
    /* The car is placed again as the player's, with its setup's fuel and tyres (sub_47FA60): nothing of a service of the
       AI's is still owed to it. The game sets the tank and the tyres within the service itself (sub_563220); the port's
       owed fuel and service (need_fuel, need_service, done at the car's next step under the AI) must not outlive the
       placement. Until 21 November 2026 they did: after a stop that put the car in its garage, Escape and Drive gave the
       player the setup's 4 L, and the next Toggle AI Control set the tank back to the stop's 51 L. */
    g_bot[PL_ID].need_fuel = 0;
    g_bot[PL_ID].need_service = 0;
    g_bot[PL_ID].svc_mask = g_bot[PL_ID].svc_repair = g_bot[PL_ID].svc_jacks = 0;
    g_bot[PL_ID].svc_flow = 0;
}

void ai_player_pose(float pos[3], float rot[9]) {
    pose_now(&g_bot[PL_ID], pos, rot);
    pose_model(&g_bot[PL_ID], pos, rot);
}

float ai_player_steer_input(void) {
    return g_pl_ai ? sim_fmaxf(-1.0f, sim_fminf(1.0f, g_bot[PL_ID].cmd.steer)) : 0;
}

float ai_player_brake(void) {
    return g_pl_ai ? g_bot[PL_ID].brake : 0;
}

float ai_player_throttle(void) {
    return g_pl_ai ? g_bot[PL_ID].thr_out : 0;
}

void ai_player_lap(int laps, float clock) {
    Bot *b = &g_bot[PL_ID];
    b->laps = laps;
    /* The pit decision 2 s after the line (spec_stands 3.4); clock < 0: the laps alone (the car just taken). */
    if (g_pl_ai && clock >= 0) b->line_check = clock + 2.0f;
}

void ai_player_pit_plan(float fuel_to, int mask, int repair) {
    g_pl_fuel_to = fuel_to;
    g_pl_mask = mask;
    g_pl_repair = repair;
}

int ai_player_stops(void) {
    return g_pl_stops;
}

int ai_player_stop_view(AiPlayerStop *s) {
    const Bot *b = &g_bot[PL_ID];
    const AiVeh *v = veh_of(b);
    if (!s) return 0;
    memset(s, 0, sizeof(*s));
    if (!g_pl_ai) return 0;
    s->asked = b->want_pit || b->to_box;
    s->stop = b->state == ST_STOP;
    s->t0 = b->svc_t0;
    s->until = b->stop_until;
    s->flow = b->svc_flow;
    s->from = b->svc_from;
    s->to = b->fuel_target > 0 ? b->fuel_target : v->cap;
    s->flow_t0 = b->svc_flow_t0;
    s->rate = v->fill;
    s->be = b->svc_be;
    s->bp = b->svc_bp;
    s->bd = b->svc_bd;
    s->fuel_conc = v->fuel_conc;
    s->tire_conc = v->tire_conc;
    s->dmg_conc = v->dmg_t[3];
    return 1;
}

/* The port's animated pit crew (crew.h, not the game's): each wheel's jacks of the AI's service of the player's car as
   jack_lifts lifts them, the clock its lift is full and the clock it drops (the end of its line or of the tyres' part);
   a wheel whose tyre is not changed keeps down <= up. 0 when the AI is not serving the car at its stall. */
int ai_player_crew_jacks(float up[4], float down[4]) {
    const Bot *b = &g_bot[PL_ID];
    int w, lifted[4];
    for (w = 0; w < 4; w++) {
        up[w] = 1e9f;
        down[w] = -1e9f;
    }
    if (!g_pl_ai || b->state != ST_STOP) return 0;
    bot_jack_windows(b, b->svc_mask, up, down, lifted);
    for (w = 0; w < 4; w++) {
        if (down[w] > up[w] && b->svc_hold[w] > down[w]) down[w] = b->svc_hold[w];
    }
    return 1;
}

int ai_crew_stop(int index, AiCrewStop *s) {
    const Bot *b;
    int w, lifted[4], repair = 0;
    if (index < 0 || index >= g_count || !s) return 0;
    b = &g_bot[index];
    memset(s, 0, sizeof(*s));
    if (b->remote) {
        /* a remote car: its stop as its machine serves it (ai_remote_stop), none without one */
        if (b->rm_stop_on) {
            *s = b->rm_stop;
        } else {
            s->call = s->app = -1.0f;
            s->t0 = s->until = -1.0f;
            s->flow_end = s->flow_t0 - 1.0f;
        }
    } else {
        s->heading = b->crew_on && b->state != ST_STOP && b->state == ST_PIT && !b->outbound;
        s->stop = b->state == ST_STOP;
        s->call = b->crew_on ? b->crew_call : -1.0f;
        s->app = b->crew_on ? b->crew_app : -1.0f;
        s->t0 = b->svc_t0;
        s->until = b->stop_until;
        s->flow_t0 = b->svc_flow_t0;
        s->flow_end = b->svc_flow_t0 - 1.0f;
        if (b->svc_flow) {
            const AiVeh *v = veh_of(b);
            float to = b->fuel_target > 0 ? b->fuel_target : v->cap;
            if (v->fill > 0 && to > b->svc_from + 0.05f) s->flow_end = b->svc_flow_t0 + (to - b->svc_from) / v->fill;
        }
        /* the tyres: its last service's, or before it its plan as the stop will draw it (service_plan, nothing written) */
        if (b->crew_on && !(b->svc_t0 >= b->crew_call)) service_plan_of(b, veh_of(b), &s->plan, &repair);
        else s->plan = b->crew_mask;
        bot_jack_windows(b, b->crew_mask, s->up, s->down, lifted);
        for (w = 0; w < 4; w++) {
            if (s->down[w] > s->up[w] && b->svc_hold[w] > s->down[w]) s->down[w] = b->svc_hold[w];
        }
    }
    memcpy(s->stall, b->stall, sizeof(s->stall));
    s->stall_yaw = b->stall_yaw;
    memcpy(s->home, b->home, sizeof(s->home));
    s->home_yaw = b->home_yaw;
    memcpy(s->wheel, b->crew_wheel, sizeof(s->wheel));
    s->front_z = b->front_z;
    s->body = b->body;
    str_copy(s->veh_file, sizeof(s->veh_file), b->veh_file);
    return 1;
}

void ai_remote_stop(int index, const AiCrewStop *s) {
    Bot *b;
    if (index < 0 || index >= g_count || !s || !g_bot[index].remote) return;
    b = &g_bot[index];
    if (s->call >= 0 && (!b->rm_stop_on || b->rm_stop.call != s->call)) b->rm_wheels_due = 1;
    b->rm_stop = *s;
    b->rm_stop_on = s->call >= 0;
}

int ai_player_home(void) {
    int home = g_pl_ai && g_pl_home;
    g_pl_home = 0;
    return home;
}

int ai_player_retired(int *why) {
    const Bot *b = &g_bot[PL_ID];
    if (!g_pl_ai || !b->retired) return 0;
    if (why) *why = b->dnf_why;
    return b->retired;
}

int ai_player_debug_line(char *out, size_t cap) {
    const Bot *b = &g_bot[PL_ID];
    TrackPoint p;
    float cl = 0;
    if (!g_pl_ai || !out) return 0;
    if (b->wp >= 0 && wp_line(b->wp, &p)) cl = point_lat(&p, b->pos);
    snprintf(out, cap, "aitoggle: bot st=%d v=%.1f x=%.2f z=%.2f wp=%d br=%d ln=%d lat=%.2f off=%.2f g=%d rpm=%.0f thr=%.2f brk=%.2f sw=%.3f pit=%d box=%d out=%d "
             "rec=%d ret=%d fm=%d yel=%d yq=%d fpl=%d ys=%d yst=%d fuel=%.1f pace=%.3f aggr=%.3f fl=%d fol=%d fx=%.1f pe=%d pp=%.1f slot=%d/%d sec1=%d fo=%.2f",
             b->state, b->speed, b->pos[0], b->pos[2], b->wp, b->branch, b->line, cl, b->off1, b->gear, b->rpm, b->thr_out, b->brake, b->cmd.steer,
             b->want_pit, b->to_box, b->outbound, b->rec, b->retired, b->form, b->yel, b->yq, g_fpl.on, g_pl_ystat, g_yel.state, b->fuel, b->pace_now, b->aggr,
             g_files_load, b->follow, b->fx, form_partner(b->ffile, b->frank),
             form_partner(b->ffile, b->frank) >= 0 ? ent_prog(form_partner(b->ffile, b->frank)) : 0.0f, b->slot_armed, b->slot_wp, b->sec1, b->fout);
    return 1;
}

float ai_steer_input(int index) {
    const Bot *b;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    return sim_fmaxf(-1.0f, sim_fminf(1.0f, b->cmd.steer));
}

float ai_brake(int index) {
    if (index < 0 || index >= g_count) return 0;
    return g_bot[index].brake;
}

void ai_wheels(int index, float steer[4], float roll[4], float offset[4][3]) {
    const Bot *b;
    int k;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    for (k = 0; k < 4; k++) {
        if (steer) steer[k] = b->wsteer[k];
        if (roll) roll[k] = b->wroll[k];
        if (offset) memcpy(offset[k], b->woff[k], sizeof(b->woff[k]));
    }
}

void ai_disc_temps(int index, float t[4]) {
    const Bot *b;
    if (index < -1 || index >= g_count) return;
    b = index < 0 ? sc_bot() : &g_bot[index];
    memcpy(t, b->disc_t, sizeof(b->disc_t));
}

void ai_wheel_spin(int index, float spin[4], int tread[4]) {
    const Bot *b;
    int k;
    if (index < -1 || index >= g_count) return;
    b = index < 0 ? sc_bot() : &g_bot[index];
    memcpy(spin, b->wspin, sizeof(b->wspin));
    /* ~Tread Per Wheel (port.h): each wheel its own compound's image; the game's: the car's, on the four. */
    for (k = 0; tread && k < 4; k++) tread[k] = port_on(PORT_TREAD_PER_WHEEL) ? b->tread_w[k] : b->tread_img;
}

int ai_body(int index) {
    if (index < 0 || index >= g_count) return 0;
    return g_bot[index].tmp_body > 0 ? g_bot[index].tmp_body : g_bot[index].body;
}

int ai_own_body(int index) {
    return index >= 0 && index < g_count ? g_bot[index].body : 0;
}

int ai_vehicle_rules(int index) {
    if (index == -2) return g_lead.loaded ? veh_of(sc_bot())->rules : 0;
    if (index < 0) return g_veh0.rules;
    if (index >= g_count) return 0;
    return veh_of(&g_bot[index])->rules;
}

const char *ai_vehicle_file(int index) {
    if (index == -2) return g_lead.loaded ? sc_bot()->veh_file : "";
    return index >= 0 && index < g_count ? g_bot[index].veh_file : "";
}

/* The pieces knocked off an AI car, or the safety car, and not put back (physics.h PHYS_GONE_* bits): its own state's. */
unsigned ai_parts_gone(int index) {
    if (index >= 0 && index < g_count && g_bot[index].remote) return 0x3FFFFu & ~g_bot[index].rm_parts;
    if (index < 0 || index >= g_count || !g_bot[index].car) return 0;
    return phys_state_parts_gone(g_bot[index].car);
}

unsigned ai_sc_parts_gone(void) {
    const Bot *b = sc_bot();
    return b->car ? phys_state_parts_gone(b->car) : 0;
}

int ai_sc_body(void) {
    return g_sc_body;
}

/* Parked within 2 m of its garage spot (spec_perf 3.1, 3.5: Garage Detail and the visible-car weight). */
int ai_driver_out(int index) {
    return index >= 0 && index < g_count && g_bot[index].driver_out;
}

int ai_in_garage(int index) {
    const Bot *b;
    float dx, dz;
    if (index < 0 || index >= g_count) return 0;
    b = &g_bot[index];
    dx = b->pos[0] - b->home[0];
    dz = b->pos[2] - b->home[2];
    return b->speed < 0.5f && dx * dx + dz * dz < 4.0f;
}

int ai_rival_box(int index, float lo[3], float hi[3], float cg[3]) {
    const AiVeh *v;
    if (index < 0 || index >= g_count) return 0;
    v = veh_of(&g_bot[index]);
    if (!v->box) return 0;
    memcpy(lo, v->box_lo, sizeof(v->box_lo));
    memcpy(hi, v->box_hi, sizeof(v->box_hi));
    memcpy(cg, v->cg, sizeof(v->cg));
    return 1;
}

int ai_rival(int index, float pos[3], float rot[9], float vel[3]) {
    const Bot *b;
    if (index < 0 || index >= g_count || !pos || !rot || !vel) return 0;
    b = &g_bot[index];
    if (b->state == ST_GARAGE || (b->remote && (b->rm_hidden || !b->rm_collide))) return 0;
    pose_now(b, pos, rot);
    memcpy(vel, b->vel, sizeof(float) * 3);
    return 1;
}

int ai_shown(int index, float pos[3], float rot[9], float vel[3]) {
    const Bot *b;
    if (index < 0 || index >= g_count || !pos || !rot || !vel) return 0;
    b = &g_bot[index];
    if (!b->remote) return ai_rival(index, pos, rot, vel);
    if (b->rm_hidden) return 0;
    pose_now(b, pos, rot);
    memcpy(vel, b->vel, sizeof(float) * 3);
    return 1;
}

int ai_garage_line(char *out, size_t cap) {
    size_t n;
    int k;
    if (!out || cap == 0) return 0;
    n = (size_t)snprintf(out, cap, "garages: player %d/%d", g_pl_pit, g_pl_spot);
    for (k = 0; k < g_count && n < cap; k++) {
        const Bot *b = &g_bot[k];
        const char *stem = strrchr(b->veh_file, '/');
        int d = b->slot - 1;
        if (b->booted || d < 0 || d >= g_wk_room) continue;
        n += (size_t)snprintf(out + n, cap - n, " %d:%s=%d/%d", b->slot, stem ? stem + 1 : b->veh_file, g_wk_pit[d], g_wk_spot[d]);
    }
    return 1;
}

int ai_pit_info(int index, int *pit, int *place) {
    if (index < 0 || index >= g_count) return 0;
    *pit = g_bot[index].team;
    *place = g_bot[index].place;
    return 1;
}

void ai_livery(int index, char *dir, size_t dcap, char *livery, size_t lcap) {
    const Bot *b;
    if (dir && dcap) dir[0] = 0;
    if (livery && lcap) livery[0] = 0;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    if (dir && dcap) str_copy(dir, dcap, b->veh_dir);
    if (livery && lcap) str_copy(livery, lcap, b->livery);
}

/* A remote car's driver at the wheel now (a multiplayer hot swap, spec_multijoueur 6.2: the vehicle's current driver,
   sub_47F770). */
void ai_net_driver(int index, const char *name) {
    if (index < 0 || index >= g_count || !name || !name[0]) return;
    str_copy(g_bot[index].name, sizeof(g_bot[index].name), name);
}

void ai_driver(int index, char *name, size_t ncap, char *team, size_t tcap, char *cls, size_t ccap) {
    const Bot *b;
    if (index < 0 || index >= g_count) return;
    b = &g_bot[index];
    if (name && ncap) str_copy(name, ncap, b->name[0] ? b->name : "AI");
    if (team && tcap) str_copy(team, tcap, b->team_name);
    if (cls && ccap) str_copy(cls, ccap, b->cls);
}
