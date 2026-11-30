/* msim.h -- NFS Most Wanted (PC 1.3) car simulation, ported 1:1 to C99.
 *
 * Frame: MW physics frame, Y up, Z forward, X right.  Matrices are row-vector
 * (row 0 = right, 1 = up, 2 = forward, 3 = position), as UMath::Matrix4.
 * Wheel order 0=FL 1=FR 2=RL 3=RR.  Units: metres, seconds, kg, N, rad/s.
 *
 * One MsimCar = RigidBody/RBVehicle + Chassis/SuspensionRacer + EngineRacer.
 * msim_step() runs one 1/60 s MW sim tick:
 *   RigidBody::OnBeginFrame (RBVehicle staging variant): integrate last
 *     frame's force/torque, clear, add gravity
 *   [object collisions: host, before msim_step_end_frame... see below]
 *   RigidBody::OnEndFrame: UpdateCollider (body ground normal), DoDrag,
 *     ShouldSleep   [world collisions are the host's job]
 *   behaviours in BEHAVIOR_ORDER: EngineRacer::OnTaskSimulate, then
 *     SuspensionRacer::OnTaskSimulate.
 * No world/object collision is done here: use msim_set_position /
 * msim_set_velocity / msim_apply_impulse / msim_on_collision.
 * msim_step() does not allocate.
 */
#ifndef MSIM_H
#define MSIM_H

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ specs */
/* field names = MW attribute names, units as in attributes.bin
 * (AxlePair = [front, rear]) */
typedef struct {
    int n_torque; float torque[9];                 /* ft-lb, IDLE..MAX_RPM */
    int n_speed_limiter; float speed_limiter[2];   /* mph */
    int n_engine_braking; float engine_braking[3];
    float flywheel_mass, max_rpm, red_line, idle;
} MsimEngineSpec;

typedef struct {
    int n_gear_ratio; float gear_ratio[9];         /* [0]=reverse [1]=neutral [2]=1st ... */
    int n_differential; float differential[3];     /* front, rear, centre */
    int n_gear_efficiency; float gear_efficiency[9];
    float torque_converter, torque_split, clutch_slip, optimal_shift, shift_speed, final_gear;
} MsimTransSpec;

typedef struct {
    float shock_digression[2], spring_progression[2], travel[2], ride_height[2], track_width[2];
    float shock_ext_stiffness[2], shock_stiffness[2], spring_stiffness[2], shock_valving[2], swaybar_stiffness[2];
    float roll_center, wheel_base, shock_blowout, aero_cg, render_motion, front_axle;
    float aero_coefficient, front_weight_bias, drag_coefficient;
    float roll_speed, dive_speed, squat_speed;     /* Carbon chassis only (game == 1); unused by MW */
} MsimChassisSpec;

typedef struct {
    int n_yaw_control; float yaw_control[4];
    float grip_scale[2], dynamic_grip[2], aspect_ratio[2], rim_size[2], static_grip[2], section_width[2];
    float steering, yaw_speed;
    /* Carbon tires only (game == 1; 0 for MW): DRIFT_YAW_CONTROL (c51eb1a1) and the drift ramp rate
     * (layout +0x7c, hash 7db55397), both read by SuspensionRacer::DoDrifting (NFSC 6f8fa0) */
    int n_drift_yaw_control; float drift_yaw_control[12];
    float drift_ramp_rate;
} MsimTireSpec;

typedef struct { float brake_lock[2], brakes[2], ebrake; } MsimBrakeSpec;

typedef struct { float low_boost, spool_time_down, vacuum, spool, spool_time_up, psi, high_boost; } MsimInductionSpec;

typedef struct {
    float nos_disengage, torque_boost, flow_rate, recharge_min, nos_capacity, recharge_max,
          recharge_max_speed, recharge_min_speed;
} MsimNosSpec;

typedef struct {
    float mass;               /* pvehicle MASS */
    float tensor_scale[3];    /* pvehicle TENSOR_SCALE */
    float cg[3];              /* rigidbodyspecs CG (overwritten by Chassis::SetCOG every tick) */
    float drag[3], drag_angular[3];
    float gravity, sleep_velocity;
    float dimension[3];       /* RBComplexParams.fdimension = root collision Bounds half extents */
    float pivot[3];           /* root Bounds fPivot (render ModelOffset source), info only */
} MsimBodySpec;

/* Physics::Upgrades::Type order */
enum { MSIM_UP_TIRES, MSIM_UP_BRAKES, MSIM_UP_CHASSIS, MSIM_UP_TRANSMISSION, MSIM_UP_ENGINE,
       MSIM_UP_INDUCTION, MSIM_UP_NOS, MSIM_UP_COUNT };

/* one baked car: [0] = level-0 part, [1]/[2] = blend end points for levels 1..max */
typedef struct {
    const char *name, *attr, *note;
    MsimBodySpec body;
    MsimTireSpec tires[3];
    MsimBrakeSpec brakes[3];
    MsimChassisSpec chassis[3];
    MsimTransSpec transmission[3];
    MsimEngineSpec engine[3];
    MsimInductionSpec induction[3];
    MsimNosSpec nos[3];
    int max_level[MSIM_UP_COUNT];
    int game;                 /* 0 = MW PC 1.3 record, 1 = Carbon PC 1.4 record (MsimSpecs.game) */
} MsimCarDef;

typedef struct {
    MsimBodySpec body;
    MsimTireSpec tires;
    MsimBrakeSpec brakes;
    MsimChassisSpec chassis;
    MsimTransSpec transmission;
    MsimEngineSpec engine;
    MsimInductionSpec induction;
    MsimNosSpec nos;
    int game;                 /* 0 = MW (default), 1 = Carbon deltas (see msim.c "Carbon") */
} MsimSpecs;

extern const MsimCarDef msim_mw_cars[];
extern const int msim_mw_num_cars;
extern const MsimCarDef msim_carbon_cars[];
extern const int msim_carbon_num_cars;
/* k_cars name, case-insensitive; searches the MW table, then the Carbon table (no name is in both) */
const MsimCarDef *msim_find_car(const char *name);
/* levels[MSIM_UP_COUNT] (NULL = all stock).  Physics::Upgrades::SetLevel:
 * level<=0 -> part [0]; else t = level/max_level, lerp([1],[2],t). */
void msim_specs_build(const MsimCarDef *def, const int *levels, MsimSpecs *out);

/* ------------------------------------------------------------ surfaces */
/* key = simsurface collection key (identity for Wheel::UpdateSurface), stick = STICK seconds */
typedef struct { unsigned key; float rolling_resistance, drive_grip, lateral_grip, stick; } MsimSurface;
typedef struct { const char *name; unsigned key; float rolling_resistance, drive_grip, lateral_grip, stick; } MsimSurfaceDef;
const MsimSurfaceDef *msim_find_surface(const char *name);
/* game 0 = MW table, 1 = Carbon table (falls back to the MW table when the name is not in Carbon's).
 * Every surface name in both tables has identical values, so msim_find_surface is already exact for
 * Carbon cars on the shared names (asphalt, grass, dirt, gravel, cobble, concrete, ...). */
const MsimSurfaceDef *msim_find_surface_game(const char *name, int game);
extern const MsimSurfaceDef msim_mw_surfaces[];
extern const int msim_mw_num_surfaces;
/* Carbon GLOBAL simsurface records (same fields); msim_find_surface searches the MW table only */
extern const MsimSurfaceDef msim_carbon_surfaces[];
extern const int msim_carbon_num_surfaces;

/* ground query: world point (wheel hub or body origin) -> height of the ground
 * straight below/above it, unit normal, surface.  Return 0 = no ground. */
typedef int (*MsimGroundFn)(void *user, const float pos[3], float *height, float normal[3], MsimSurface *surf);

/* ------------------------------------------------------------ state */
typedef struct { float data[33]; float time[33]; int slots; float window, total, avg;
                 unsigned char nsamples; int oldest, cur; } MsimAvgWindow;

typedef struct {
    /* Wheel */
    float normal[4];          /* ground normal, w = signed penetration of the hub */
    float position[3];
    float force[3];
    float air_time;
    float local_arm[3];
    float compression;
    float world_arm[3];
    float velocity[3];
    MsimSurface surface;
    float surface_stick;
    float tolerance;          /* WWorldPos tolerance (info) */
    MsimSurface wpos_surface; /* last surface the ground query returned (WWorldPos) */
    /* SuspensionRacer::Tire */
    float radius, brake, ebrake, av, load, lateral_force, longitude_force, drive_torque, brake_torque;
    float lateral_boost, traction_boost, slip, last_torque, road_speed, angular_acc, traction;
    float bottom_out_time, slip_angle, traction_circle[2], max_slip, grip_boost, drift_friction, lateral_speed;
    int brake_locked, last_sign;
    float drag_reduction;
    int index, axle;
} MsimTire;

typedef struct MsimCar {
    MsimSpecs s;
    /* rigid body (RigidBody::Volatile + RigidBody) */
    float pos[3], lin_vel[3], ang_vel[3], force[3], torque[3];
    float orient[4];          /* quaternion x,y,z,w */
    float mat[4][4];          /* bodyMatrix, row 3 = 0,0,0,1 (position kept in pos) */
    float inv_world_tensor[4][4];
    float inertia[3];
    float mass, oom, radius;
    float cog[3], dim[3];
    float ground_normal[4];   /* body WWorldPos normal, w = signed penetration of the origin */
    int state;                /* 0 awake, 1 asleep */
    unsigned status;
    int levers_in_contact;    /* host body-vs-ground contacts (RigidBody::leversInContact) */
    int had_collision;        /* host: object/world collision this frame (HasHadCollision) */
    /* chassis */
    float jump_time, jump_altitude, tire_heat;
    /* SuspensionRacer */
    MsimTire tire[4];
    float game_breaker;
    int num_on_ground;
    float last_ground_collision;
    int drift_state; float drift_value;
    int burnout_state; float burnout_time, burnout_traction, burnout_allow;
    struct { float previous, wheels[2], maximum, last_maximum, last_input;
             MsimAvgWindow input_average, input_speed_coeff_average;
             float collision_timer, wall_nose_turn, wall_side_turn, yaw_control; } steer;
    /* EngineRacer */
    float drive_torque_out; int gear; float shift_timer, throttle, spool, psi, induction_boost;
    float shift_up[10], shift_down[10];
    float eng_av, eng_aa, trans_v, nos_capacity, nos_boost, nos_engaged, clutch_rpm_diff;
    int engine_braking; float sport_shifting;
    float rpm; int shift_status, shift_potential;
    float peak_torque, peak_torque_rpm, max_hp;
    int clutch_state; float clutch_time, clutch_engage_time;
    /* PVehicle */
    float speed, abs_speed;   /* signed (forward) and absolute |v| */
    float sim_time;           /* Sim::GetTime() */
    /* raw inputs (set by msim_set_input) */
    float in_gas, in_brake, in_ebrake, in_steer;
    /* InputControls after InputPlayer processing (what the behaviours read) */
    float ctl_gas, ctl_brake, ctl_ebrake, ctl_steer; int ctl_nos;
    int in_nos, in_automatic;
    int in_shift_req;         /* +1 up / -1 down, consumed on the next step */
    int player_steering;      /* IHumanAI::IsPlayerSteering: human path else AI path */
    int is_player;            /* owner->IsPlayer(): game-breaker 0, NOS recharge allowed */
    int handling_setting;     /* PlayerSettings::Handling, default 1 */
    int staging;              /* IVehicle::IsStaging */
    int drag_style;           /* driver_style == STYLE_DRAG */
    float catchup_cheat;      /* ICheater::GetCatchupCheat (AI only; 0 for humans) */
    int has_cheater;
    /* host hooks */
    MsimGroundFn ground; void *ground_user;
    /* outputs */
    int gear_changes; int last_shift_dir;
    /* Carbon SuspensionRacer (game == 1) DoDrifting state: +0x1a4 speed at drift entry, +0x1a8 entered
     * flag, +0x1b4 drift ramp (constructor-zeroed only, like the retail object) */
    float drift_entry_speed; int drift_entered; float drift_ramp;
} MsimCar;

/* ------------------------------------------------------------ API */
void msim_init(MsimCar *car, const MsimSpecs *specs, MsimGroundFn ground, void *user);
/* PVehicle reset: place, zero velocities, Wheel::InitPosition per wheel,
 * engine/suspension Reset.  orient = quaternion (x,y,z,w) in MW frame. */
void msim_reset(MsimCar *car, const float pos[3], const float orient[4]);
void msim_set_input(MsimCar *car, float gas, float brake, float ebrake, float steer, int nos,
                    int shift_up, int shift_down, int automatic);
void msim_step(MsimCar *car, float dt);          /* MW: dt = 1/60 */
#define MSIM_DT (1.0f / 60.0f)

void msim_set_position(MsimCar *car, const float pos[3]);
void msim_set_orientation(MsimCar *car, const float q[4]);
void msim_set_velocity(MsimCar *car, const float lin[3], const float ang[3]);
/* impulse (N*s) at world point; changes velocities immediately (wakes body) */
void msim_apply_impulse(MsimCar *car, const float impulse[3], const float world_point[3]);
/* SuspensionRacer::OnCollision: type 0 object, 1 world(wall), 2 ground.
 * impulse = impulse magnitude on this car; vectors may be NULL for ground. */
void msim_on_collision(MsimCar *car, int type, float impulse, const float normal[3], const float position[3],
                       const float closing_vel[3], const float body_vel[3]);
void msim_match_speed(MsimCar *car, float speed);  /* PVehicle::SetSpeed -> engine + tires MatchSpeed */

/* rest pose on flat ground (y=0 plane): settles with no input; returns body
 * origin height above ground, pitch (rad, +nose up), per-wheel compression. */
void msim_rest_pose(const MsimSpecs *specs, float *origin_height, float *pitch, float compression[4]);

/* ------------------------------------------------------------ getters (MW ISuspension / IEngine) */
float msim_GetCompression(const MsimCar *c, int i);
float msim_GetRideHeight(const MsimCar *c, int i);          /* INCH2METERS(RIDE_HEIGHT[axle]) */
float msim_GetWheelRadius(const MsimCar *c, int i);
float msim_GetWheelAngularVelocity(const MsimCar *c, int i);
float msim_GetWheelSlip(const MsimCar *c, int i);
float msim_GetWheelSkid(const MsimCar *c, int i);            /* lateral speed */
float msim_GetToleratedSlip(const MsimCar *c, int i);
int   msim_IsWheelOnGround(const MsimCar *c, int i);
float msim_GetWheelSteer(const MsimCar *c, int i);           /* MW Angle units (1 = 360 deg) */
void  msim_GetWheelLocalPos(const MsimCar *c, int i, float out[3]);
void  msim_GetWheelPos(const MsimCar *c, int i, float out[3]);
void  msim_GetWheelVelocity(const MsimCar *c, int i, float out[3]);
float msim_GetWheelLoad(const MsimCar *c, int i);
float msim_GetWheelSlipAngle(const MsimCar *c, int i);
int   msim_GetNumWheelsOnGround(const MsimCar *c);
float msim_GetRenderMotion(const MsimCar *c);
float msim_GetRPM(const MsimCar *c);
float msim_GetMinRPM(const MsimCar *c);
float msim_GetMaxRPM(const MsimCar *c);
float msim_GetRedline(const MsimCar *c);
float msim_GetHorsePower(const MsimCar *c);
float msim_GetMinHorsePower(const MsimCar *c);
float msim_GetMaxHorsePower(const MsimCar *c);
int   msim_GetGear(const MsimCar *c);       /* GearID: 0 R, 1 N, 2 = 1st ... */
int   msim_GetTopGear(const MsimCar *c);
int   msim_IsGearChanging(const MsimCar *c);
int   msim_GetGearChangeCount(const MsimCar *c);
int   msim_GetLastShiftDir(const MsimCar *c);   /* +1 up, -1 down */
float msim_GetSpeedometer(const MsimCar *c);    /* m/s */
float msim_GetMaxSpeedometer(const MsimCar *c);
float msim_GetSpeed(const MsimCar *c);          /* PVehicle::GetSpeed, signed m/s */
float msim_GetInductionPSI(const MsimCar *c);
float msim_GetInductionSpool(const MsimCar *c);
float msim_GetNOSCapacity(const MsimCar *c);
float msim_GetNOSBoost(const MsimCar *c);
int   msim_IsNOSEngaged(const MsimCar *c);
int   msim_HasNOS(const MsimCar *c);
int   msim_IsStaging(const MsimCar *c);
float msim_GetShiftPoint(const MsimCar *c, int from_gear, int to_gear);
void  msim_GetPose(const MsimCar *c, float pos[3], float q[4], float mat[4][4]);

/* ------------------------------------------------------------ pure functions (oracle-tested) */
float msim_atan2a(float o, float a);                       /* VU0_Atan2, MW Angle */
float msim_table(const float *t, int n, float mn, float mx, float x);   /* Table::GetValue */
float msim_engine_torque_ftlb(const MsimEngineSpec *e, float rpm);       /* Physics::Info::Torque */
float msim_wheel_diameter(const MsimTireSpec *t, int front);
float msim_induction_boost(const MsimEngineSpec *e, const MsimInductionSpec *ind, float rpm, float spool, float *psi);

#ifdef __cplusplus
}
#endif
#endif
