/* msim.c -- NFS Most Wanted (PC 1.3) car simulation, 1:1 C99 port.
 * Sources: MW decomp (Physics/Behaviors/SuspensionRacer.cpp, Chassis.cpp,
 * EngineRacer.cpp, RigidBody.cpp, RBVehicle.cpp, PhysicsInfo.cpp, Wheel.h,
 * UMath/UVectorMath, bMath bATan, Misc/Table), checked against SPEED.EXE
 * (PC 1.3) by disassembly and the unicorn oracle (E:/re-tools/msimtest).
 * See msim.h for frame / units / API.  Comments "MW:" name the original. */
#include "msim.h"
#include <math.h>
#include <string.h>
#include <ctype.h>
#include <stddef.h>

#define EPS 0.000001f
#define PI_F 3.14159265358979f
#define TWO_PI_F 6.2831855f
#define MPH2MPS(x) ((x) * 0.44703001f)
#define MPS2MPH(x) ((x) * 2.23699f)
#define KPH2MPS(x) ((x) * 0.27777779f)
#define DEG2ANGLE(x) ((x) * (1.0f / 360.0f))
#define ANGLE2DEG(x) ((x) * 360.0f)
#define ANGLE2RAD(x) ((x) * TWO_PI_F)
#define RAD2ANGLE(x) ((x) * (1.0f / TWO_PI_F))
#define DEG2RAD(x) ((x) * 0.017453292f)
#define RAD2DEG(x) ((x) * 57.29578f)
#define INCH2METERS(x) ((x) * 0.0254f)
/* console source: rpm / 9.5492958f; the PC 1.3 exe always multiplies by the constant 0.10471976f
   (0x3dd67750 at 0x8a9398, 27 fmul sites, no fdiv), which differs in the last bit (whole-loop oracle:
   rev-limiter clamp of the transmission speed) */
#define RPM2RPS(x) ((x) * 0.10471976f)
#define RPS2RPM(x) ((x) * 9.549296f)
#define LBIN2NM(x) ((x) * 175.1268f)
#define FTLB2NM(x) ((x) * 1.3558f)
#define NM2FTLB(x) ((x) * 0.73756215f)
#define FTLB2HP(ftlb, rpm) ((ftlb) * (rpm) / 5252.0f)
#define NM2HP(nm, rpm) ((nm) * 0.7376f * (rpm) / 5252.0f)

typedef float v3[3];

/* ================================================================ UMath */
static float fmaxf_(float a, float b) { return a > b ? a : b; }
static float fminf_(float a, float b) { return a < b ? a : b; }
static float Clamp(float a, float mn, float mx) { return fmaxf_(mn, fminf_(a, mx)); }  /* UMath::Clamp */
static float Ramp(float a, float mn, float mx) {                                        /* UMath::Ramp */
    double range = (double)mx - (double)mn;     /* x87 as MW 0x401ae0: the range stays in a register */
    return range > (double)EPS ? Clamp((float)(((double)a - (double)mn) / range), 0.0f, 1.0f) : 0.0f;
}
static float Limit(float a, float l) {                                                 /* UMath::Limit */
    if (a * l <= 0.0f) return a; /* MW: opposite signs (or zero): unchanged */
    return l > 0.0f ? fminf_(a, l) : fmaxf_(a, l);
}
static float Lerp(float a, float b, float t) { return a + (b - a) * t; }
static float Sina(float a) { return sinf(a * TWO_PI_F); }
static float Abs(float a) { return fabsf(a); }
static float Sq(float a) { return a * a; }

static void vset(v3 r, float x, float y, float z) { r[0] = x; r[1] = y; r[2] = z; }
static void vcpy(v3 r, const v3 a) { r[0] = a[0]; r[1] = a[1]; r[2] = a[2]; }
static void vadd(v3 r, const v3 a, const v3 b) { r[0] = a[0] + b[0]; r[1] = a[1] + b[1]; r[2] = a[2] + b[2]; }
static void vsub(v3 r, const v3 a, const v3 b) { r[0] = a[0] - b[0]; r[1] = a[1] - b[1]; r[2] = a[2] - b[2]; }
static void vscale(v3 r, const v3 a, float s) { r[0] = a[0] * s; r[1] = a[1] * s; r[2] = a[2] * s; }
static void vscaleadd(v3 r, const v3 a, float s, const v3 b) {  /* UMath::ScaleAdd: r = a*s + b */
    float x = a[0] * s + b[0], y = a[1] * s + b[1], z = a[2] * s + b[2];
    r[0] = x; r[1] = y; r[2] = z;
}
static float vdot(const v3 a, const v3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float vlensq(const v3 a) { return vdot(a, a); }
static float vlen(const v3 a) { return sqrtf(vlensq(a)); }
static void vcross(v3 r, const v3 a, const v3 b) {
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    r[0] = x; r[1] = y; r[2] = z;
}
static void vunit(v3 r, const v3 a) {  /* UMath::Unit: v * rsqrt(lensq) (no zero guard, like VU0) */
    float l = vlensq(a);
    float s = l > 0.0f ? 1.0f / sqrtf(l) : 0.0f;
    vscale(r, a, s);
}
/* UMath::Rotate(v, m): row vectors */
static void vrot(v3 r, const v3 v, const float m[4][4]) {
    float x = v[0] * m[0][0] + v[1] * m[1][0] + v[2] * m[2][0];
    float y = v[0] * m[0][1] + v[1] * m[1][1] + v[2] * m[2][1];
    float z = v[0] * m[0][2] + v[1] * m[1][2] + v[2] * m[2][2];
    r[0] = x; r[1] = y; r[2] = z;
}
/* transpose rotate (RigidBody::ConvertWorldToLocal) */
static void vrot_t(v3 r, const v3 v, const float m[4][4]) {
    float x = v[0] * m[0][0] + v[1] * m[0][1] + v[2] * m[0][2];
    float y = v[0] * m[1][0] + v[1] * m[1][1] + v[2] * m[1][2];
    float z = v[0] * m[2][0] + v[1] * m[2][1] + v[2] * m[2][2];
    r[0] = x; r[1] = y; r[2] = z;
}
static void m4mul(float r[4][4], const float a[4][4], const float b[4][4]) {  /* r[i][j] = sum a[i][k] b[k][j] */
    float t[4][4]; int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { float s = 0.0f; for (k = 0; k < 4; k++) s += a[i][k] * b[k][j]; t[i][j] = s; }
    memcpy(r, t, sizeof(t));
}
/* UVectorMath quattom4 */
static void quattom4(const float q[4], float m[4][4]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float xx = x * x * 2.0f, yy = y * y * 2.0f, zz = z * z * 2.0f;
    float xy = x * y * 2.0f, xz = x * z * 2.0f, yz = y * z * 2.0f;
    float xw = x * w * 2.0f, yw = y * w * 2.0f, zw = z * w * 2.0f;
    m[0][0] = 1.0f - (yy + zz); m[0][1] = xy + zw; m[0][2] = xz - yw; m[0][3] = 0.0f;
    m[1][0] = xy - zw; m[1][1] = 1.0f - (xx + zz); m[1][2] = yz + xw; m[1][3] = 0.0f;
    m[2][0] = xz + yw; m[2][1] = yz - xw; m[2][2] = 1.0f - (xx + yy); m[2][3] = 0.0f;
    m[3][0] = 0.0f; m[3][1] = 0.0f; m[3][2] = 0.0f; m[3][3] = 1.0f;
}
/* bMath bATan with bFastATanTable, VU0_Atan2 (MW Angle units: 1 = 360 deg) */
static const unsigned short bFastATanTable[258] = {
    0,    41,   81,   122,  163,  204,  244,  285,  326,  367,  407,  448,  489,  529,  570,  610,  651,  692,  732,  773,  813,  854,  894,  935,
    975,  1015, 1056, 1096, 1136, 1177, 1217, 1257, 1297, 1337, 1377, 1417, 1457, 1497, 1537, 1577, 1617, 1656, 1696, 1736, 1775, 1815, 1854, 1894,
    1933, 1973, 2012, 2051, 2090, 2129, 2168, 2207, 2246, 2285, 2324, 2363, 2401, 2440, 2478, 2517, 2555, 2594, 2632, 2670, 2708, 2746, 2784, 2822,
    2860, 2897, 2935, 2973, 3010, 3047, 3085, 3122, 3159, 3196, 3233, 3270, 3307, 3344, 3380, 3417, 3453, 3490, 3526, 3562, 3599, 3635, 3670, 3706,
    3742, 3778, 3813, 3849, 3884, 3920, 3955, 3990, 4025, 4060, 4095, 4129, 4164, 4199, 4233, 4267, 4302, 4336, 4370, 4404, 4438, 4471, 4505, 4539,
    4572, 4605, 4639, 4672, 4705, 4738, 4771, 4803, 4836, 4869, 4901, 4933, 4966, 4998, 5030, 5062, 5094, 5125, 5157, 5188, 5220, 5251, 5282, 5313,
    5344, 5375, 5406, 5437, 5467, 5498, 5528, 5559, 5589, 5619, 5649, 5679, 5708, 5738, 5768, 5797, 5826, 5856, 5885, 5914, 5943, 5972, 6000, 6029,
    6058, 6086, 6114, 6142, 6171, 6199, 6227, 6254, 6282, 6310, 6337, 6365, 6392, 6419, 6446, 6473, 6500, 6527, 6554, 6580, 6607, 6633, 6660, 6686,
    6712, 6738, 6764, 6790, 6815, 6841, 6867, 6892, 6917, 6943, 6968, 6993, 7018, 7043, 7068, 7092, 7117, 7141, 7166, 7190, 7214, 7238, 7262, 7286,
    7310, 7334, 7358, 7381, 7405, 7428, 7451, 7475, 7498, 7521, 7544, 7566, 7589, 7612, 7635, 7657, 7679, 7702, 7724, 7746, 7768, 7790, 7812, 7834,
    7856, 7877, 7899, 7920, 7942, 7963, 7984, 8005, 8026, 8047, 8068, 8089, 8110, 8131, 8151, 8172, 8192, 8192,
};
static unsigned short bATan(float x, float y) {
    int quad = 0; unsigned short a;
    if (x < 0.0f) { quad = 1; x = -x; }
    if (y < 0.0f) { quad ^= 3; y = -y; }
    if (x > y) {
        int i = (int)(((double)y / (double)x) * 65536.0);   /* x87: ratio kept in a register (MW 0x45df17) */
        const unsigned short *t = &bFastATanTable[i >> 8];
        a = (unsigned short)(t[0] + (((t[1] - t[0]) * (i & 0xff)) >> 8));
    } else if (y > x) {
        int i = (int)(((double)x / (double)y) * 65536.0);
        const unsigned short *t = &bFastATanTable[i >> 8];
        a = (unsigned short)(16384 - (t[0] + (((t[1] - t[0]) * (i & 0xff)) >> 8)));
    } else if (y == 0.0f) {
        a = 0;
    } else {
        a = 8192;
    }
    if (quad == 0) return a;
    if (quad == 3) return (unsigned short)-a;
    if (quad == 1) return (unsigned short)(32768 - a);
    return (unsigned short)(32768 + a);
}
float msim_atan2a(float o, float a) {
    float x = EPS < fabsf(a) ? a : 0.0f;
    float y = EPS < fabsf(o) ? o : 0.0f;
    short b = (short)bATan(x, y);
    return b / 65536.0f;
}
#define Atan2a msim_atan2a

/* Misc/Table: Table::GetValue, Graph::GetValue, tGraph<float>::GetValue */
float msim_table(const float *t, int n, float mn, float mx, float arg) {
    float mult = (n - 1) / (mx - mn);
    float normarg = mult * (arg - mn);
    int index = (int)normarg; float ind, delta;
    if (index < 0 || normarg < 0.0f) return t[0];
    if (index >= n - 1) return t[n - 1];
    ind = (float)index;
    if (ind > normarg) ind -= 1.0f;
    delta = normarg - ind;
    return (1.0f - delta) * t[index] + delta * t[index + 1];
}
typedef struct { float x, y; } Pt;
static float graph_value(const Pt *p, int n, float x) {      /* Graph::GetValue */
    int i;
    if (n > 1) {
        if (x <= p[0].x) return p[0].y;
        if (x >= p[n - 1].x) return p[n - 1].y;
        for (i = 0; i < n - 1; i++) {
            if (x >= p[i].x && x < p[i + 1].x) {
                float dy = p[i + 1].y - p[i].y, dx = p[i + 1].x - p[i].x;
                if (fabsf(dx) > 1e-06f) return (x - p[i].x) / dx * dy + p[i].y;
                return dy * 0.5f + p[i].y;
            }
        }
    }
    return p[0].y;
}
static float tgraph_value(const Pt *p, int n, float x) {     /* tGraph<float>::GetValue */
    int i;
    if (n > 1) {
        if (x <= p[0].x) return p[0].y;
        if (x >= p[n - 1].x) return p[n - 1].y;
        for (i = 0; i < n - 1; i++) {
            if (x >= p[i].x && x < p[i + 1].x) {
                float b = (x - p[i].x) / (p[i + 1].x - p[i].x);
                return p[i + 1].y * b + p[i].y * (1.0f - b);
            }
        }
        return 0.0f; /* MW: value left unset (NaN x); not reachable for finite x */
    }
    return n > 0 ? p[0].y : 0.0f;
}

/* Misc/Table AverageWindow (slots = (int)(window*60+0.5)) */
static void avgw_init(MsimAvgWindow *a, float window, float freq) {
    memset(a, 0, sizeof(*a));
    a->slots = (int)(window * freq + 0.5f);
    a->window = window;
}
static void avgw_reset(MsimAvgWindow *a, float v) {
    int i;
    for (i = 0; i < a->slots; i++) { a->data[i] = v; a->time[i] = 0.0f; }
    a->total = v * a->slots;
    a->avg = 0.0f; a->nsamples = 0; a->oldest = 0; a->cur = 0;
}
static void avgw_record(MsimAvgWindow *a, float v, float now) {
    if (a->data[a->cur] == 0.0f && a->time[a->cur] == 0.0f) a->nsamples++;
    else a->total -= a->data[a->cur];
    a->total += v;
    a->data[a->cur] = v;
    a->time[a->cur] = now;
    while (now - a->time[a->oldest] > a->window) {
        if (a->time[a->oldest] > 0.0f) {
            a->total -= a->data[a->oldest];
            a->data[a->oldest] = 0.0f; a->time[a->oldest] = 0.0f;
            a->nsamples--;
        }
        if (++a->oldest >= a->slots) a->oldest = 0;
    }
    a->cur++;
    a->avg = a->total / (float)(int)a->nsamples;
    if (a->cur >= a->slots) a->cur = 0;
}

/* ================================================================ SuspensionRacer::Tire */
static const float LoadSens[7][6] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.2f, 2.3f, 3.0f, 3.0f, 2.8f},
    {0.0f, 1.7f, 3.2f, 4.3f, 5.1f, 5.2f},
    {0.0f, 1.8f, 3.5f, 4.9f, 5.8f, 6.1f},
    {0.0f, 1.83f, 3.6f, 5.0f, 5.96f, 6.4f},
    {0.0f, 1.86f, 3.7f, 5.1f, 6.13f, 6.7f},
    {0.0f, 1.9f, 3.8f, 5.2f, 6.3f, 7.1f},
};
#define LOADSENS(i, x) msim_table(LoadSens[i], 6, 0.0f, 10.0f, (x))
static const float BrakingTorque = 4.0f, EBrakingTorque = 10.0f;
static const float RollingFriction = 2.0f, WheelMomentOfInertia = 10.0f;
static const float TireForceEllipseRatio = 1.5f;
#define kOneMPH MPH2MPS(1.0f)

/* tire spec accessors (AxlePair .At(axle)) */
#define TS(c) (&(c)->s.tires)
#define BS(c) (&(c)->s.brakes)

static void tire_ctor(MsimTire *t, float radius, int index) {
    memset(t, 0, sizeof(*t));
    t->radius = fmaxf_(radius, 0.1f);
    t->index = index; t->axle = index >> 1;
    t->lateral_boost = 1.0f; t->traction_boost = 1.0f; t->traction = 1.0f;
    t->traction_circle[0] = 1.0f; t->traction_circle[1] = 1.0f;
    t->max_slip = 0.5f; t->grip_boost = 1.0f; t->drift_friction = 1.0f;
    t->last_sign = 1; /* WAS_ZERO */
}
static void tire_begin_frame(MsimTire *t, float max_slip, float grip_boost, float traction_boost, float drag_reduction) {
    t->max_slip = max_slip;
    t->drive_torque = 0.0f; t->brake_torque = 0.0f;
    vset(t->force, 0, 0, 0);
    t->lateral_force = 0.0f; t->longitude_force = 0.0f;
    t->traction_circle[0] = 1.0f; t->traction_circle[1] = 1.0f;
    t->traction_boost = traction_boost; t->grip_boost = grip_boost;
    t->drift_friction = 1.0f; t->drag_reduction = drag_reduction;
}
static void tire_apply_drive(MsimTire *t, float tq) { if (!t->brake_locked) t->drive_torque += tq; }
static void tire_apply_brake(MsimTire *t, float tq) { if (!t->brake_locked) t->brake_torque += tq; }
static float tire_total_torque(const MsimTire *t) { return t->drive_torque + t->brake_torque; }

/* PC SPEED.EXE: result additionally multiplied by (int)pLatForceMultipliers[2] == 1 */
static float tire_lateral_force(const MsimTire *t, const MsimTireSpec *sp, float load, float slip_angle) {
    float angle = ANGLE2DEG(slip_angle);
    float norm_angle = angle * 0.5f;
    int tab = (int)norm_angle;
    float extra;
    load *= 0.001f;
    extra = norm_angle - tab;
    load *= 0.8f;
    if (tab > 5) {
        return sp->grip_scale[t->axle] * 1000.0f * t->grip_boost * 2.5f * LOADSENS(6, load);
    } else {
        float low = LOADSENS(tab, load), high = LOADSENS(tab + 1, load);
        return sp->grip_scale[t->axle] * 1000.0f * t->grip_boost * 2.5f * (extra * (high - low) + low);
    }
}
static float tire_pilot_factor(const MsimTire *t, float speed) {
    float v;
    if (t->brake_locked) return 1.0f;
    if (t->av < 0.0f) return 1.0f;
    if (t->index < 2) return 1.0f;
    v = Clamp((speed - MPH2MPS(30.0f)) / MPH2MPS(20.0f), 0.0f, 1.0f);
    return v * (1.0f - 0.85f) + 0.85f;
}
static void tire_check_brake_lock(MsimTire *t, const MsimBrakeSpec *b, float ground_force) {
    float brake_spec = b->brake_lock[t->axle] * FTLB2NM(b->brakes[t->axle]) * BrakingTorque;
    float ebrake_spec = FTLB2NM(b->ebrake) * EBrakingTorque;
    float bt = t->brake * brake_spec, ebt = t->ebrake * ebrake_spec;
    float avail = (bt + ebt) * 1.2f;
    if (avail > ground_force * t->radius + fabsf(t->av) * 100.0f) {
        t->brake_locked = avail > 1.0f;
        t->av = 0.0f;
    } else {
        t->brake_locked = 0;
    }
}
static void tire_check_sign(MsimTire *t) {
    if (t->last_sign == 0) { if (t->av < 0.0f) t->av = 0.0f; }
    else if (t->last_sign == 2 && t->av > 0.0f) t->av = 0.0f;
    if (t->av > EPS) t->last_sign = 0;
    else if (t->av < -EPS) t->last_sign = 2;
    else t->last_sign = 1;
}
static void tire_update_free(MsimTire *t, const MsimBrakeSpec *b, float dT) {
    t->load = 0.0f; t->slip = 0.0f; t->traction = 0.0f; t->slip_angle = 0.0f;
    tire_check_brake_lock(t, b, 0.0f);
    if (t->brake_locked) {
        t->angular_acc = 0.0f; t->av = 0.0f;
    } else {
        float brake_spec = FTLB2NM(b->brakes[t->axle]) * BrakingTorque;
        float ebrake_spec = FTLB2NM(b->ebrake) * EBrakingTorque;
        float bt = t->brake * brake_spec, ebt = t->ebrake * ebrake_spec;
        tire_apply_brake(t, t->av > 0.0f ? -bt : bt);
        tire_apply_brake(t, t->av > 0.0f ? -ebt : ebt);
        t->angular_acc = tire_total_torque(t) / WheelMomentOfInertia;
        t->av += t->angular_acc * dT;
    }
    tire_check_sign(t);
    t->lateral_force = 0.0f; t->longitude_force = 0.0f;
}
/* carbon: 0 = MW SuspensionRacer::Tire::UpdateLoaded (SPEED.EXE 0x69dc..),
 * 1 = Carbon non-drift path (NFSC.exe 0x6ee920): no traction circle / force ellipse,
 * plus the standing-launch cut (launch_cut, decided by the caller from the Chassis state:
 * body speed < 2 && gas > 0.999999 && brake < 1e-6 && ebrake < 1e-6 && gear > NEUTRAL). */
static float tire_update_loaded(MsimTire *t, const MsimTireSpec *sp, const MsimBrakeSpec *b, float lat_vel, float fwd_vel,
                                float body_speed, float load, float dT, int carbon, int launch_cut) {
    float brake_spec = FTLB2NM(b->brakes[t->axle]) * BrakingTorque;
    float ebrake_spec = FTLB2NM(b->ebrake) * EBrakingTorque;
    float dyn = sp->dynamic_grip[t->axle], stat = sp->static_grip[t->axle];
    float fwd_acc, bt, ebt, abs_fwd, groundfriction, slip_speed, dynamicfriction, skid_speed, pilot, len_force, max_force, max_slip;
    int use_ellipse;
    if (t->load <= 0.0f && !t->brake_locked) t->av = fwd_vel / t->radius;
    fwd_acc = (fwd_vel - t->road_speed) / dT;
    t->road_speed = fwd_vel;
    t->load = fmaxf_(load, 0.0f);
    t->lateral_speed = lat_vel;
    bt = t->brake * brake_spec;
    ebt = t->ebrake * ebrake_spec;
    abs_fwd = fabsf(fwd_vel);
    if (abs_fwd < 1.0f) {
        bt = -t->brake * load * fwd_vel / t->radius;
        ebt = -t->ebrake * load * fwd_vel / t->radius;
        tire_apply_drive(t, -t->drive_torque * t->ebrake);
        tire_apply_brake(t, bt);
        tire_apply_brake(t, ebt);
    } else {
        tire_apply_brake(t, t->av > 0.0f ? -bt : bt);
        tire_apply_brake(t, t->av > 0.0f ? -ebt : ebt);
    }
    t->slip_angle = Atan2a(lat_vel, abs_fwd);
    groundfriction = 0.0f;
    slip_speed = t->av * t->radius - fwd_vel;
    dynamicfriction = 1.0f;
    t->slip = slip_speed;
    skid_speed = sqrtf(slip_speed * slip_speed + lat_vel * lat_vel);
    pilot = tire_pilot_factor(t, body_speed);
    if (skid_speed > EPS && (lat_vel != 0.0f || fwd_vel != 0.0f)) {
        float slipgf;
        dynamicfriction = dyn * t->traction_boost;
        dynamicfriction *= pilot;
        groundfriction = t->load * dynamicfriction / skid_speed;
        slipgf = t->load * dynamicfriction / sqrtf(fwd_vel * fwd_vel + lat_vel * lat_vel);
        tire_check_brake_lock(t, b, abs_fwd * slipgf);
    }
    if (t->traction < 1.0f || t->brake_locked) {
        t->longitude_force = groundfriction;
        t->longitude_force *= slip_speed;
        t->lateral_force = -groundfriction * lat_vel;
        if (body_speed < kOneMPH && dynamicfriction > 0.1f) {
            t->lateral_force /= dynamicfriction;
            t->longitude_force /= dynamicfriction;
        }
        t->longitude_force = Limit(t->longitude_force, tire_total_torque(t) / t->radius);
    } else {
        t->brake_locked = 0;
        t->longitude_force = tire_total_torque(t) / t->radius;
        t->lateral_force = tire_lateral_force(t, sp, t->load, fabsf(t->slip_angle));
        if (lat_vel > 0.0f) t->lateral_force = -t->lateral_force;
    }
    t->lateral_force *= t->lateral_boost;
    if (t->traction >= 1.0f && !t->brake_locked) {
        float acc_diff = t->angular_acc * t->radius - fwd_acc;
        t->longitude_force += acc_diff * WheelMomentOfInertia / t->radius;
    }
    use_ellipse = 0;
    if (!carbon) {
        if (tire_total_torque(t) * fwd_vel > 0.0f && !t->brake_locked) {
            use_ellipse = 1;
            t->longitude_force *= TireForceEllipseRatio;
        }
        t->lateral_force *= t->traction_circle[0];
        t->longitude_force *= t->traction_circle[1];
    }
    len_force = sqrtf(t->lateral_force * t->lateral_force + t->longitude_force * t->longitude_force);
    max_force = t->load * stat * t->traction_boost * t->drift_friction;
    max_force *= pilot;
    if (carbon && launch_cut) {          /* NFSC 0x6eefbb */
        max_force *= 0.2f;
        t->slip *= 10.0f;
    }
    t->traction = 1.0f;
    max_slip = t->max_slip;
    if (len_force > max_force && len_force > 0.001f) {
        float ratio = max_force / len_force;
        if (carbon && launch_cut) {
            t->traction = ratio * 0.2f;
            t->lateral_force *= ratio;
            t->longitude_force = ratio * t->longitude_force * 6.0f;
        } else {
            t->traction = ratio;
            t->lateral_force *= ratio;
            t->longitude_force *= ratio;
        }
        max_slip = (ratio * ratio) * max_slip;
    } else if (use_ellipse) {
        t->longitude_force *= 0.6666666865348816f;   /* SPEED.EXE 0x69e03a: multiply, not /1.5 */
    }
    if (fabsf(slip_speed) > max_slip) t->traction *= max_slip / fabsf(slip_speed);
    t->lateral_force *= t->surface.lateral_grip;
    t->longitude_force *= t->surface.drive_grip;
    if (fwd_vel > 1.0f) {
        t->longitude_force -= Sina(t->slip_angle) * t->lateral_force * t->drag_reduction / sp->grip_scale[t->axle];
    } else {
        t->lateral_force *= fminf_(fabsf(lat_vel), 1.0f);
    }
    if (t->brake_locked) {
        t->angular_acc = 0.0f;
    } else {
        if (t->traction < 1.0f) {
            float torque = (tire_total_torque(t) - t->longitude_force * t->radius + t->last_torque) * 0.5f;
            float rr, eff;
            t->last_torque = torque;
            rr = RollingFriction * t->surface.rolling_resistance;
            eff = torque - t->av * rr;
            t->angular_acc = (eff / WheelMomentOfInertia) - (t->traction * t->slip) / (t->radius * dT);
        }
        t->angular_acc = Lerp(t->angular_acc, fwd_acc / t->radius, t->traction);
    }
    t->av += t->angular_acc * dT;
    tire_check_sign(t);
    return t->lateral_force;
}
static void tire_match_speed(MsimTire *t, float speed) {
    t->av = speed / t->radius; t->road_speed = speed; t->traction = 1.0f; t->brake_locked = 0;
    t->slip = 0.0f; t->angular_acc = 0.0f; t->last_torque = 0.0f; t->brake = 0.0f; t->ebrake = 0.0f; t->lateral_speed = 0.0f;
}

/* ================================================================ Physics::Info */
/* attribute array access: index past Num_X reads the default data area (0) */
static float at(const float *a, int n, int i) { return (i >= 0 && i < n) ? a[i] : 0.0f; }
#define GEAR_RATIO(c, g) at((c)->s.transmission.gear_ratio, (c)->s.transmission.n_gear_ratio, (g))
#define GEAR_EFF(c, g) at((c)->s.transmission.gear_efficiency, (c)->s.transmission.n_gear_efficiency, (g))

static float info_downforce(const MsimChassisSpec *ch, float speed) { return speed * 2 * ch->aero_coefficient * 1000.0f; }
static float info_engine_inertia(const MsimEngineSpec *e, int loaded) {
    float scale = loaded ? 1.0f : 0.35f;
    return scale * (e->flywheel_mass * 0.025f + 0.25f);
}
static int info_induction_type(const MsimInductionSpec *ind) {  /* 0 none, 1 turbo, 2 supercharger */
    if (ind->high_boost > 0.0f || ind->low_boost > 0.0f) return ind->spool > 0.0f ? 1 : 2;
    return 0;
}
/* tunings are always NULL for msim (MW: player tuning sliders, Physics::Tunings) */
static float info_nos_boost(const MsimNosSpec *n) { return n->torque_boost + 1.0f; }
static float info_nos_capacity(const MsimNosSpec *n) { return n->nos_capacity; }
static float info_induction_rpm(const MsimEngineSpec *e, const MsimInductionSpec *ind) {
    return ind->spool * (e->red_line - e->idle) + e->idle;
}
float msim_induction_boost(const MsimEngineSpec *e, const MsimInductionSpec *ind, float rpm, float spool, float *psi) {
    float rpm_min, rpm_max, ib, spool_rpm, high, low, drag;
    if (psi) *psi = 0.0f;
    spool = Clamp(spool, 0.0f, 1.0f);
    rpm_min = e->idle; rpm_max = e->red_line;
    ib = 0.0f;
    spool_rpm = info_induction_rpm(e, ind);
    high = ind->high_boost; low = ind->low_boost; drag = ind->vacuum;
    if (high > 0.0f || low > 0.0f) {
        if (rpm >= spool_rpm) {
            float r = Ramp(rpm, spool_rpm, rpm_max);
            ib = (float)((1.0 - (double)r) * low + (double)r * high);          /* MW 0x66bdd7 */
            if (psi) *psi = (float)((double)Ramp(ib, 0.0f, fmaxf_(high, low)) * ind->psi * spool);
        } else if (drag < 0.0f) {
            float r = Ramp(rpm, rpm_min, spool_rpm);
            ib = r * drag;
            if (psi) *psi = (float)-((double)Ramp(-ib, 0.0f, fmaxf_(high, low)) * ind->psi * r);   /* MW 0x66beb6 */
        }
    }
    return ib * spool;
}
/* Sim/UTil.h UTIL_InterprolateIndex */
static unsigned interp_index(int last, float v, float mn, float mx, float *ratio) {
    /* x87 as MW 0x673043: the scaled position stays in a register, only the fraction is stored */
    double x = ((double)v - (double)mn) / ((double)mx - (double)mn) * (double)last;
    unsigned idx = (unsigned)x;
    *ratio = (float)(x - (double)idx);
    return idx;
}
static double engine_torque_ftlb_x87(const MsimEngineSpec *e, float rpm) {   /* MW 0x672fe0, unrounded result */
    float mn = e->idle, mx = e->max_rpm;
    unsigned n = (unsigned)e->n_torque;
    rpm = Clamp(rpm, e->idle, e->red_line);
    if (n > 1) {
        float ratio; unsigned idx = interp_index((int)n - 1, rpm, mn, mx, &ratio);
        float p = at(e->torque, e->n_torque, (int)idx);
        unsigned i2 = (n - 1) < idx + 1 ? (n - 1) : idx + 1;
        return ((double)at(e->torque, e->n_torque, (int)i2) - (double)p) * (double)ratio + (double)p;
    }
    return 0.0;
}
float msim_engine_torque_ftlb(const MsimEngineSpec *e, float rpm) {   /* Physics::Info::Torque */
    return (float)engine_torque_ftlb_x87(e, rpm);
}
float msim_wheel_diameter(const MsimTireSpec *t, int front) {
    int axle = front ? 0 : 1;
    float d = INCH2METERS(t->rim_size[axle]);
    return d + t->section_width[axle] * 0.001f * 2.0f * (t->aspect_ratio[axle] * 0.01f);
}
#define G_REVERSE 0
#define G_NEUTRAL 1
#define G_FIRST 2
static int info_shift_points(const MsimTransSpec *tr, const MsimEngineSpec *e, const MsimInductionSpec *ind,
                             float *up, float *down, unsigned numpts) {
    int i, j, top; float redline;
    unsigned ngr = (unsigned)tr->n_gear_ratio;
    for (i = 0; i < (int)numpts; ++i) { up[i] = 0.0f; down[i] = 0.0f; }
    if (numpts < ngr) return 0;
    redline = e->red_line;
    top = (int)ngr - 1;
    for (j = G_FIRST; j < top; ++j) {
        float g1 = at(tr->gear_ratio, tr->n_gear_ratio, j), g2 = at(tr->gear_ratio, tr->n_gear_ratio, j + 1);
        float rpm = (redline + e->idle) * 0.5f, mx = rpm; int flag = 0;
        if (rpm < redline) {
            while (!flag) {
                /* MW passes (rpm=1.0, spool=max): argument order as in the original */
                float cur = msim_engine_torque_ftlb(e, mx) * (msim_induction_boost(e, ind, 1.0f, mx, 0) + 1.0f), sut;
                if (fabsf(g1) > 0.00001f) {
                    float nrpm = g2 / g1 * mx;
                    sut = msim_engine_torque_ftlb(e, nrpm) * (msim_induction_boost(e, ind, 1.0f, nrpm, 0) + 1.0f) * g2 / g1;
                } else sut = 0.0f;
                if (sut > cur) break;
                mx += 50.0f;
                flag = !(mx < redline);
            }
            if (!flag) up[j] = mx;
        } else flag = 1;
        if (flag) up[j] = redline - 100.0f;
        down[j + 1] = fabsf(g1) > 0.00001f ? (g2 / g1) * up[j] : 0.0f;
    }
    up[top] = e->red_line;
    return 1;
}
static float info_speedometer(const MsimCar *c, float rpm, int gear) {
    const MsimEngineSpec *e = &c->s.engine;
    float speed = 0.0f;
    float gr = GEAR_RATIO(c, gear) * c->s.transmission.final_gear;
    float range = e->red_line - e->idle, limiter;
    gr = fabsf(gr);
    if (gr > 0.0f && range > 0.0f) {
        float wr = msim_wheel_diameter(&c->s.tires, 0) * 0.5f, wf = msim_wheel_diameter(&c->s.tires, 1) * 0.5f;
        float avg = (wr + wf) * 0.5f;
        float crpm = (rpm - e->idle) / gr / range * e->red_line;
        speed = RPM2RPS(crpm) * avg;
    }
    limiter = MPH2MPS(at(e->speed_limiter, e->n_speed_limiter, 0));
    if (limiter > 0.0f) speed = fminf_(speed, limiter);
    return speed;
}

/* ================================================================ Chassis */
typedef struct {
    float matrix[4][4];
    v3 local_vel; float gas_input;
    v3 linear_vel; float brake_input;
    v3 angular_vel; float ground_effect;
    v3 cog; float ebrake_input;
    v3 dimension; float steer_input;
    v3 local_angular_vel; float slipangle;
    v3 inertia; float mass;
    v3 world_cog; float speed;
    float time; int flags;
    int driver_style; int gear; int blown_tires;
    float nos_boost, shift_boost;
} State;
#define ST_RIGHT(s) ((s)->matrix[0])
#define ST_UP(s) ((s)->matrix[1])
#define ST_FWD(s) ((s)->matrix[2])
#define ST_POS(s) ((s)->matrix[3])
#define STYLE_DRAG 1

static float chassis_ride_height(const MsimCar *c, int idx) { return INCH2METERS(c->s.chassis.ride_height[idx / 2]); }
/* game 0 = MW SuspensionRacer::OnTaskSimulate inline / Chassis::Compute*Scale (SPEED.EXE);
 * game 1 = Carbon (NFSC.exe OnTaskSimulate 0x703bc7, ComputeLateralGripScale 0x6de890, ComputeTractionScale 0x6de920) */
static float chassis_max_slip(const State *s, int game) {
    float r = Ramp(s->speed, 10.0f, 71.0f) + 0.5f;
    if (s->gear == G_REVERSE) r = game == 1 ? 1.5f : 71.0f;
    return r;
}
static const float TractionVsSpeed[10] = {0.909f, 1.045f, 1.09f, 1.09f, 1.09f, 1.09f, 1.09f, 1.045f, 1.0f, 1.0f};
static const float GripVsSpeed[10] = {0.833f, 0.958f, 1.008f, 1.0167f, 1.033f, 1.033f, 1.033f, 1.0167f, 1.0f, 1.0f};
static float chassis_grip_scale(const State *s, int game) {
    if (game == 1) {
        /* NFSC returns (table * 1.2 + IsDrafting) converted to bool (fucompp with 0 -> 1.0 / 0.0);
         * the table is > 0 everywhere, so the grip boost is exactly 1.0 */
        float g = msim_table(GripVsSpeed, 10, 0.0f, 1.0f, Ramp(s->speed, 0.0f, MPH2MPS(85.0f))) * 1.2f;
        return g != 0.0f ? 1.0f : 0.0f;
    }
    if (s->driver_style == STYLE_DRAG) return 3.0f;
    return msim_table(GripVsSpeed, 10, 0.0f, 1.0f, Ramp(s->speed, 0.0f, MPH2MPS(85.0f))) * 1.2f;
}
static float chassis_traction_scale(const State *s, int game) {
    float r;
    if (s->driver_style == STYLE_DRAG && game != 1) r = 1.1f;   /* Carbon: no drag branch */
    else r = msim_table(TractionVsSpeed, 10, 0.0f, 1.0f, Ramp(s->speed, 0.0f, MPH2MPS(85.0f))) * 1.1f;
    if (s->gear == G_REVERSE) r = 2.0f;
    return r;
}

/* forward decls (rigid body) */
static void rb_resolve(MsimCar *c, const v3 f, const v3 t);
static void rb_resolve_force_at(MsimCar *c, const v3 f, const v3 p);
static void rb_damp(MsimCar *c, float amount);
static void rb_world_to_local(const MsimCar *c, v3 r, const v3 v) { vrot_t(r, v, c->mat); }

static void chassis_tire_heat(MsimCar *c, const State *s) {
    int i;
    if (s->flags & 1) {
        for (i = 0; i < 4; ++i) {
            if (c->tire[i].slip > 0.5f) {
                c->tire_heat += s->time / 3.0f;
                c->tire_heat = fminf_(c->tire_heat, 1.0f);
                return;
            }
        }
    } else if (c->tire_heat > 0.0f) {
        c->tire_heat -= s->time / 6.0f;
        c->tire_heat = fmaxf_(c->tire_heat, 0.0f);
    }
}
static int chassis_sleep(MsimCar *c, const State *s) {
    int i;
    if (s->flags & 1) return 0;
    if (s->speed < 0.5f) {
        if (c->num_on_ground == 4 && (s->brake_input + s->ebrake_input > 0.0f) && s->gas_input == 0.0f) {
            if (vlen(s->angular_vel) < 0.25f && !c->had_collision) {
                if (s->speed < EPS) rb_damp(c, 1.0f);
                else rb_damp(c, 1.0f - s->speed);
                for (i = 0; i < 4; ++i) c->tire[i].av = 0.0f;
                return 1;
            }
        }
    }
    if (s->speed < 1.0f) {
        if (vlen(s->angular_vel) < 0.25f && s->gas_input <= 0.0f) {
            v3 v, w, f, t;
            vcpy(v, s->local_vel); vcpy(w, s->local_angular_vel);
            rb_world_to_local(c, f, c->force);
            rb_world_to_local(c, t, c->torque);
            v[0] *= s->speed;
            w[1] *= s->speed;
            f[0] = -f[0] * (1.0f - s->speed);
            t[1] = -t[1] * (1.0f - s->speed);
            vrot(v, v, s->matrix); vrot(w, w, s->matrix); vrot(t, t, s->matrix); vrot(f, f, s->matrix);
            rb_resolve(c, f, t);
            vcpy(c->lin_vel, v);
            vcpy(c->ang_vel, w);
            return 2;
        }
    }
    return 0;
}
static void chassis_ackerman(const MsimCar *c, float steering, const State *s, float left[4], float right[4]) {
    int going_right = 1;
    float wb = c->s.chassis.wheel_base, wt = c->s.chassis.track_width[0];
    float si = ANGLE2RAD(steering), so, s0, s1, ca, sa; v3 r, l;
    if (si > PI_F) si -= TWO_PI_F;
    if (si < 0.0f) { going_right = 0; si = -si; }
    so = (wb * si) / (wt * si + wb);
    if (going_right) { s0 = si; s1 = so; } else { s1 = -si; s0 = -so; }
    ca = cosf(s0); sa = sinf(s0);
    vset(r, sa, 0.0f, ca); vrot(r, r, s->matrix);
    right[0] = r[0]; right[1] = r[1]; right[2] = r[2]; right[3] = s0;
    ca = cosf(s1); sa = sinf(s1);
    vset(l, sa, 0.0f, ca); vrot(l, l, s->matrix);
    left[0] = l[0]; left[1] = l[1]; left[2] = l[2]; left[3] = s1;
}
static void chassis_set_cog(MsimCar *c, float extra_bias, float extra_ride) {
    const MsimChassisSpec *ch = &c->s.chassis;
    float fz = ch->front_axle, rz = fz - ch->wheel_base;
    float dim_y = c->dim[1];
    float fw = (ch->front_weight_bias + extra_bias) * 0.01f, cgz, cgy;
    if (c->num_on_ground == 0) fw = 0.5f;
    cgz = (fz - rz) * fw + rz;
    cgy = INCH2METERS(ch->roll_center) - (dim_y + fmaxf_(INCH2METERS(ch->ride_height[0] + extra_ride), INCH2METERS(ch->ride_height[1] + extra_ride)));
    vset(c->cog, 0.0f, cgy, cgz);
}
static void chassis_compute_state(MsimCar *c, float dT, State *s) {
    s->time = dT;
    s->flags = 0;
    vcpy(s->inertia, c->inertia);
    vcpy(s->dimension, c->dim);
    memcpy(s->matrix, c->mat, sizeof(s->matrix));
    s->matrix[3][0] = c->pos[0]; s->matrix[3][1] = c->pos[1]; s->matrix[3][2] = c->pos[2]; s->matrix[3][3] = 1.0f;
    vcpy(s->linear_vel, c->lin_vel);
    rb_world_to_local(c, s->local_vel, c->lin_vel);
    vcpy(s->angular_vel, c->ang_vel);
    rb_world_to_local(c, s->local_angular_vel, c->ang_vel);
    s->speed = vlen(s->linear_vel);
    s->slipangle = s->local_vel[2] < 1.0f ? 0.0f : Atan2a(s->local_vel[0], s->local_vel[2]);
    s->gas_input = Clamp(c->ctl_gas, 0.0f, 1.0f);
    s->brake_input = Clamp(c->ctl_brake, 0.0f, 1.0f);
    s->ebrake_input = c->ctl_ebrake;
    s->steer_input = Clamp(c->ctl_steer, -1.0f, 1.0f);
    vcpy(s->cog, c->cog);
    s->ground_effect = c->num_on_ground * 0.25f;
    s->mass = c->mass;
    s->driver_style = c->drag_style ? STYLE_DRAG : 0;
    if (c->staging) s->flags |= 1;
    s->nos_boost = c->nos_boost;
    s->gear = c->gear;
    s->shift_boost = 1.0f;        /* IDragTransmission: drag-race only (not ported) */
    vrot(s->world_cog, s->cog, s->matrix);
    s->blown_tires = 0;           /* ISpikeable: no spike strips */
}
static void chassis_aero(MsimCar *c, const State *s, float drag_pct, float aero_pct, float front_z, float rear_z) {
    const MsimChassisSpec *ch = &c->s.chassis;
    if (drag_pct > 0.0f) {
        float drag = s->speed * drag_pct * ch->drag_coefficient;
        v3 dv, dc;
        drag += drag * (2.0f - 1.0f) * (1.0f - s->gas_input);
        vscale(dv, s->linear_vel, -drag);
        vcpy(dc, s->cog);
        if (s->ground_effect >= 0.5f) dc[1] += -0.1f * (1.0f - s->gas_input);
        vrot(dc, dc, s->matrix); vadd(dc, dc, ST_POS(s));
        rb_resolve_force_at(c, dv, dc);
    }
    if (aero_pct > 0.0f) {
        float up = fmaxf_(ST_UP(s)[1], 0.0f), fwdness, df;
        v3 md;
        if (s->ground_effect >= 0.5f) up = 1.0f;
        vcpy(md, ST_FWD(s));
        if (s->speed > 0.0001f) vscale(md, s->linear_vel, 1.0f / s->speed);
        fwdness = fmaxf_(vdot(md, ST_FWD(s)), 0.0f);
        fwdness = fmaxf_(0.4f, powf(fwdness, 0.5f));
        df = aero_pct * up * fwdness * info_downforce(ch, s->speed);
        if (s->ground_effect == 0.0f) df *= 0.8f;
        if (df > 0.0f) {
            v3 ac, f;
            vcpy(ac, s->cog);
            if (s->ground_effect != 0.0f) ac[2] = (front_z - rear_z) * (ch->aero_cg * 0.01f) + rear_z;
            vset(f, 0.0f, -df, 0.0f);
            vrot(ac, ac, s->matrix); vadd(ac, ac, ST_POS(s));
            vrot(f, f, s->matrix);
            rb_resolve_force_at(c, f, ac);
        }
    }
}
static const Pt JumpStabilization[3] = {{0.0f, 0.0f}, {0.4f, 0.15f}, {2.0f, 5.0f}};
static void unitcross(v3 r, const v3 a, const v3 b) { vcross(r, a, b); vunit(r, r); }
/* retail x87 (53-bit precision) variants: products / sums kept in registers, one float rounding at the store */
static void vcross_x87(v3 r, const v3 a, const v3 b) {
    float x = (float)((double)a[1] * b[2] - (double)a[2] * b[1]), y = (float)((double)a[2] * b[0] - (double)a[0] * b[2]);
    float z = (float)((double)a[0] * b[1] - (double)a[1] * b[0]);
    r[0] = x; r[1] = y; r[2] = z;
}
static void vunit_x87(v3 r, const v3 a) {   /* MW 0x40fe20: lensq to float, 1/sqrt kept in a register, 1e-6 guard */
    float l = (float)(((double)a[0] * a[0] + (double)a[1] * a[1]) + (double)a[2] * a[2]);
    double k = 0.0;
    if (l > 1e-6f) { double q = sqrt((double)l); if (q != 0.0) k = 1.0 / q; }
    r[0] = (float)(k * a[0]); r[1] = (float)(k * a[1]); r[2] = (float)(k * a[2]);
}
static int rb_in_ground_contact(const MsimCar *c) { return c->num_on_ground > 0 || c->levers_in_contact != 0; }
static void chassis_jump_stabilizer(MsimCar *c, const State *s) {
    int n = c->num_on_ground, resolve = 0;
    const float *gn = c->ground_normal;
    float alt = -gn[3];
    float gdot = vdot(ST_UP(s), gn);
    v3 dt = {0, 0, 0}, df = {0, 0, 0};
    if (!n) {
        float accel = 3.0f;
        c->jump_time += s->time;
        c->jump_altitude = fmaxf_(c->jump_altitude, alt);
        if (c->jump_time > 1.0f && gdot > 0.96f && c->jump_altitude > 2.0f && s->linear_vel[1] < 0.0f && alt < 6.0f) {
            float ar = 1.0f - Ramp(alt, 0.0f, 6.0f), sr = Ramp(s->speed, 0.0f, 20.0f);
            accel += ar * 10.0f * sr;
        }
        df[1] += -s->mass * accel;
        resolve = 1;
    } else {
        c->jump_time = 0.0f; c->jump_altitude = 0.0f;
    }
    if (n < 2 && ST_UP(s)[1] > 0.8f && !rb_in_ground_contact(c)) {
        float sr = Ramp(s->speed, 0.0f, 5.0f);
        float am = vlen(s->local_angular_vel);
        float damping = sr * graph_value(JumpStabilization, 3, am);
        v3 dm;
        dm[0] = s->local_angular_vel[0] * s->inertia[0]; dm[1] = s->local_angular_vel[1] * s->inertia[1]; dm[2] = s->local_angular_vel[2] * s->inertia[2];
        vscale(dm, dm, -damping);
        dm[1] = 0.0f;
        vrot(dm, dm, s->matrix);
        vadd(dt, dm, dt);
        resolve = 1;
    }
    if (n == 0 && gn[1] > 0.9f && ST_UP(s)[1] > 0.1f && gdot > 0.8f && alt > EPS) {
        float altr = 1.0f - Ramp(alt, 0.0f, 15.0f), sr = Ramp(s->speed, 0.0f, 5.0f), dot;
        v3 mo, ff, fr;
        unitcross(ff, ST_RIGHT(s), gn);
        dot = vdot(ff, ST_FWD(s));
        if (dot < 0.99f) {
            unitcross(mo, ff, ST_FWD(s));
            vscaleadd(dt, mo, s->mass * sr * altr * 40.0f * (dot - 1.0f), dt);
            resolve = 1;
        }
        unitcross(fr, gn, ST_FWD(s));
        dot = vdot(fr, ST_RIGHT(s));
        if (dot < 0.99f) {
            unitcross(mo, fr, ST_RIGHT(s));
            vscaleadd(dt, mo, s->mass * sr * 20.0f * altr * (dot - 1.0f), dt);
            resolve = 1;
        }
    }
    if (resolve) rb_resolve(c, df, dt);
}

/* ================================================================ Wheel (Physics/Wheel.h) */
static void wheel_reset(MsimTire *t) {
    t->compression = 0.0f;
    t->normal[0] = t->normal[1] = t->normal[2] = t->normal[3] = 0.0f;
    vset(t->force, 0, 0, 0);
    vset(t->velocity, 0, 0, 0);
    t->air_time = 0.0f;
    t->surface_stick = 0.0f;
    memset(&t->surface, 0, sizeof(t->surface));     /* SimSurface::kNull */
    memset(&t->wpos_surface, 0, sizeof(t->wpos_surface));
    t->tolerance = 0.1f;                             /* WWorldPos reset */
}
static void wheel_update_surface(MsimTire *t, const MsimSurface *ns) {   /* Wheel::UpdateSurface */
    if (t->surface_stick <= 0.0f) {
        t->surface = *ns;
        t->surface_stick = ns->stick;
    } else if (t->surface.key == ns->key) {
        t->surface_stick = ns->stick;
    }
}
static void wheel_update_time(MsimTire *t, float dT) {                  /* Wheel::UpdateTime */
    if (t->surface_stick > 0.0f && dT < t->surface_stick) t->surface_stick -= dT;
    else t->surface_stick = 0.0f;
}
/* ground query at a world point -> WWorldPos normal (w = signed penetration), surface */
static int ground_query(const MsimCar *c, const v3 p, float n4[4], MsimSurface *surf) {
    float h = 0.0f, n[3] = {0.0f, 1.0f, 0.0f};
    MsimSurface s; memset(&s, 0, sizeof(s));
    if (c->ground && c->ground(c->ground_user, p, &h, n, &s)) {
        n4[0] = n[0]; n4[1] = n[1]; n4[2] = n[2];
        n4[3] = (h - p[1]) * n[1];
        if (surf) *surf = s;
        return 1;
    }
    n4[3] = -1.0f;   /* WWorldPos miss: keep the old normal xyz and surface */
    return 0;
}
/* Wheel::UpdatePosition */
static int wheel_update_position(const MsimCar *c, MsimTire *t, const v3 av, const v3 lv, const float m[4][4], const v3 cog,
                                 float dT, float radius, float height) {
    v3 r, w; int hit;
    vrot(t->world_arm, t->local_arm, m);
    vadd(t->position, t->world_arm, m[3]);
    vsub(r, t->world_arm, cog);
    vcross(w, av, r);
    vadd(t->velocity, w, lv);
    t->tolerance = fminf_(fmaxf_(-t->velocity[1] * dT, 0.0f) + sqrtf(t->velocity[0] * t->velocity[0] + t->velocity[2] * t->velocity[2]) * dT + radius,
                          height * 0.5f);
    hit = ground_query(c, t->position, t->normal, &t->wpos_surface);
    wheel_update_surface(t, &t->wpos_surface);
    return hit;
}
static int tire_on_ground(const MsimTire *t) { return t->compression > 0.0f; }
static int tire_slipping(const MsimTire *t) { return t->traction >= 1.0f; }   /* MW Tire::IsSlipping (sic) */

/* ================================================================ SuspensionRacer */
#define ABSOLUTE_MAX_STEERING 45.0f
static const float SteeringRangeData[10] = {40.0f, 20.0f, 10.0f, 5.5f, 4.5f, 3.25f, 2.9f, 2.9f, 2.9f, 2.9f};
static const float SteeringSpeedData[10] = {1.0f, 1.0f, 1.0f, 0.56f, 0.5f, 0.35f, 0.3f, 0.3f, 0.3f, 0.3f};
static const float SteeringInputSpeedData[6] = {1.0f, 1.05f, 1.1f, 1.5f, 2.2f, 3.1f};
static const float SteeringInputData[6] = {1.0f, 1.05f, 1.1f, 1.2f, 1.3f, 1.4f};
/* SteeringRangeCoeff: SPEED.EXE table 0x8f8f58 / NFSC 0xa63a18 (CalculateMaxSteering, |input average|);
 * differs from SteeringInputData (0x8f8f94 / 0xa63a54, CalculateSteeringSpeed) */
static const float SteeringRangeCoeffData[6] = {1.0f, 1.0f, 1.1f, 1.2f, 1.25f, 1.35f};
static const float SteerRemap1[21] = {-1.0f,  -0.712f, -0.453f, -0.303f, -0.216f, -0.148f, -0.116f, -0.08f, -0.061f, -0.034f, 0.0f,
                                      0.034f, 0.061f,  0.08f,   0.116f,  0.148f,  0.216f,  0.303f,  0.453f, 0.712f,  1.0f};
static const Pt PostCollisionSteerReduction[4] = {{0.0f, 0.2f}, {0.2f, 0.5f}, {0.5f, 0.7f}, {0.7f, 1.0f}};
#define STEER_RANGE(v) msim_table(SteeringRangeData, 10, 0.0f, 160.0f, (v))
#define STEER_SPEED(v) msim_table(SteeringSpeedData, 10, 0.0f, 160.0f, (v))
#define STEER_RANGE_COEFF(v) msim_table(SteeringRangeCoeffData, 6, 0.0f, 1.0f, (v))
#define STEER_INPUT_COEFF(v) msim_table(SteeringInputData, 6, 0.0f, 1.0f, (v))
#define STEER_INPUT_SPEED_COEFF(v) msim_table(SteeringInputSpeedData, 6, 0.0f, 10.0f, (v))

static void steering_reset(MsimCar *c) {
    c->steer.previous = 0.0f;
    c->steer.wheels[0] = c->steer.wheels[1] = 0.0f;
    c->steer.maximum = ABSOLUTE_MAX_STEERING;
    c->steer.last_maximum = ABSOLUTE_MAX_STEERING;
    c->steer.last_input = 0.0f;
    avgw_reset(&c->steer.input_average, 0.0f);
    avgw_reset(&c->steer.input_speed_coeff_average, 0.0f);
    c->steer.collision_timer = 0.0f;
    c->steer.wall_nose_turn = 0.0f;
    c->steer.wall_side_turn = 0.0f;
    c->steer.yaw_control = 1.0f;
}
static void burnout_reset(MsimCar *c) { c->burnout_state = 0; c->burnout_time = 0.0f; c->burnout_traction = 1.0f; c->burnout_allow = 0.0f; }
enum { D_OUT = 0, D_ENTER = 1, D_IN = 2, D_EXIT = 3 };
static void drift_reset(MsimCar *c) { c->drift_state = D_OUT; c->drift_value = 0.0f; }

/* SuspensionRacer::CalculateMaxSteering (kGamePad) */
static float susp_max_steering(MsimCar *c, const State *s) {
    float steer_input = s->steer_input;
    float ms = STEER_RANGE(s->local_vel[2]);
    float tb = 1.0f - (s->gas_input + 1.0f - (s->brake_input + s->ebrake_input) * 0.5f) * 0.5f;
    float yl, yr;
    ms *= 1.45f * tb * STEER_SPEED(s->local_vel[2]) + 1.0f;
    ms *= STEER_RANGE_COEFF(Abs(c->steer.input_average.avg));
    if (c->steer.collision_timer > 0.0f) {
        float secs = 1.0f - c->steer.collision_timer;
        if (secs < 1.0f && secs > 0.0f) {
            float sc = fminf_(1.0f, s->local_vel[2] / (MPH2MPS(170.0f) * 0.7f)), cc;
            sc = 1.0f - sc;
            cc = graph_value(PostCollisionSteerReduction, 4, secs);
            ms *= sc * (1.0f - cc) + cc;
        }
    }
    yl = ANGLE2DEG(c->tire[2].slip_angle);
    yr = ANGLE2DEG(c->tire[3].slip_angle);
    if (steer_input > 0.0f && yr > 0.0f) {
        ms = fmaxf_(ms, yr);
        ms = fminf_(ms, ABSOLUTE_MAX_STEERING);
    } else if (steer_input < 0.0f && yl < 0.0f) {
        ms = fmaxf_(ms, -yl);
        ms = fminf_(ms, ABSOLUTE_MAX_STEERING);
    } else if (Abs(c->steer.input_average.avg) >= 0.5f) {
        ms = fmaxf_(ms, c->steer.last_maximum - s->time * 0.0f);
    }
    ms = fminf_(ms, ABSOLUTE_MAX_STEERING);
    c->steer.last_maximum = ms;
    return ms;
}
static float susp_steering_speed(MsimCar *c, const State *s) {      /* CalculateSteeringSpeed */
    float sis = (s->steer_input - c->steer.last_input) / s->time;
    float sp;
    avgw_record(&c->steer.input_speed_coeff_average, STEER_INPUT_SPEED_COEFF(Abs(sis)), c->sim_time);
    sp = 180.0f;
    sp *= STEER_SPEED(s->local_vel[2]);
    sp *= c->steer.input_speed_coeff_average.avg;
    return sp * STEER_INPUT_COEFF(Abs(c->steer.input_average.avg));
}
static float susp_human_steering(MsimCar *c, const State *s) {      /* DoHumanSteering (gamepad) */
    float steer_input = s->steer_input;
    float steer = c->steer.previous;
    float coeff = c->s.tires.steering, newsteer, speed;
    if (steer >= 180.0f) steer -= 360.0f;
    newsteer = steer_input * susp_max_steering(c, s) * coeff;
    newsteer = Clamp(newsteer, -ABSOLUTE_MAX_STEERING, ABSOLUTE_MAX_STEERING);
    steer_input = msim_table(SteerRemap1, 21, -1.0f, 1.0f, steer_input);
    speed = (susp_steering_speed(c, s) * coeff) * s->time;
    newsteer = Clamp(newsteer, steer - speed, steer + speed);
    c->steer.last_input = steer_input;
    c->steer.previous = newsteer;
    avgw_record(&c->steer.input_average, c->steer.last_input, c->sim_time);
    return DEG2ANGLE(newsteer);
}
static float susp_ai_steering(MsimCar *c, const State *s) {
    c->steer.maximum = ABSOLUTE_MAX_STEERING;
    /* Carbon DoSteering 0x6ef820: STEERING * 45 regardless of driver style */
    if (s->driver_style != STYLE_DRAG || c->s.game == 1) c->steer.maximum = c->s.tires.steering * ABSOLUTE_MAX_STEERING;
    return DEG2ANGLE(c->steer.maximum * s->steer_input);
}
static void rb_set_angular_velocity(MsimCar *c, const v3 w) { vcpy(c->ang_vel, w); }
static void susp_wall_steer(MsimCar *c, const State *s) {
    float wall = c->steer.wall_nose_turn;
    if (wall != 0.0f && c->num_on_ground > 2 && s->gas_input > 0.0f) {
        float dW = s->steer_input * s->gas_input * 0.125f;
        v3 chg;
        if (wall * dW < 0.0f) return;
        dW *= Abs(wall);
        vset(chg, 0.0f, dW, 0.0f);
        vrot(chg, chg, s->matrix);
        vadd(chg, s->angular_vel, chg);
        rb_set_angular_velocity(c, chg);
    }
    wall = c->steer.wall_side_turn;
    if (wall * s->steer_input * s->gas_input > 0.0f && c->num_on_ground > 2 && !s->gear) {
        float dW = -s->steer_input * s->gas_input * 0.125f;
        v3 chg;
        dW *= Abs(wall);
        vset(chg, 0.0f, dW, 0.0f);
        vrot(chg, chg, s->matrix);
        vadd(chg, s->angular_vel, chg);
        rb_set_angular_velocity(c, chg);
    }
}
static void susp_steering(MsimCar *c, const State *s, v3 right, v3 left) {
    float truesteer, r4[4], l4[4];
    if (c->player_steering) truesteer = susp_human_steering(c, s);
    else truesteer = susp_ai_steering(c, s);
    chassis_ackerman(c, truesteer, s, l4, r4);
    vset(right, r4[0], r4[1], r4[2]);
    vset(left, l4[0], l4[1], l4[2]);
    c->steer.wheels[0] = l4[3];
    c->steer.wheels[1] = r4[3];
    susp_wall_steer(c, s);
}

static const Pt BurnoutFriction[6] = {{0.0f, 1.0f}, {5.0f, 0.8f}, {9.0f, 0.9f}, {12.6f, 0.833f}, {17.1f, 0.72f}, {25.0f, 0.65f}};
static void burnout_update(MsimCar *c, float dT, float speedmph, float max_slip, int wheel, float yaw) {
    if (c->burnout_state) {
        if (speedmph > 5.0f && Abs(ANGLE2RAD(yaw)) > 0.5f) {
            burnout_reset(c);
        } else if (max_slip < 0.5f) {
            c->burnout_allow += dT;
            if (c->burnout_allow > 1.0f) burnout_reset(c);
        } else {
            c->burnout_allow = 0.0f;
            c->burnout_time -= dT;
            if (c->burnout_time < 0.0f) {
                c->burnout_state -= 1;
                c->burnout_time = 2.0f;
            }
        }
    } else if (speedmph < 20.0f) {
        if (max_slip > 0.5f) {
            float coeff = tgraph_value(BurnoutFriction, 6, max_slip);
            float cut;
            /* NFSC Burnout (6ef990): coeff * 0.7142857f (9e5954); MW: coeff / 1.4f */
            c->burnout_traction = c->s.game == 1 ? coeff * 0.71428573f : coeff / 1.4f;
            cut = 1.5f - coeff;
            c->burnout_state = (int)(6 * cut + (float)(wheel & 1));
            c->burnout_time = 2.0f;
            c->burnout_allow = 0.0f;
        }
    }
}
static float yaw_friction_boost(float yaw, float ebrake, float speed, float yawcontrol, float grade) {
    float ret, boost, bonus;
    yaw = Abs(yaw);
    ret = 1.0f + Abs(grade);
    if (ebrake > 0.5f && yaw < DEG2RAD(20.0f)) return ret;
    boost = 0.0f + (1.0f - 0.0f) * ((speed - 0.0f) / (30.0f - 0.0f));
    bonus = yaw * yawcontrol * boost;
    if (bonus > 0.35f) bonus = 0.35f;
    return ret + bonus;
}
static float engine_max_speedometer(const MsimCar *c);
static float susp_yaw_control_limit(const MsimCar *c, float speed) {
    const MsimTireSpec *t = &c->s.tires;
    float maxspeed = engine_max_speedometer(c);
    if (maxspeed <= 0.0f) return 0.0f;
    {
        float pct = fminf_(Abs(speed) / maxspeed, 1.0f);
        unsigned n = (unsigned)t->n_yaw_control;
        if (n > 1) {
            float ratio = (float)(n - 1) * pct;
            unsigned i1 = (unsigned)ratio, i2;
            float a, b;
            ratio -= (float)i1;
            i2 = (n - 1) < i1 + 1 ? (n - 1) : i1 + 1;
            a = at(t->yaw_control, t->n_yaw_control, (int)i1);
            b = at(t->yaw_control, t->n_yaw_control, (int)i2);
            return a + (b - a) * ratio;
        }
    }
    return at(t->yaw_control, t->n_yaw_control, 0);
}
static const Pt DriftStabilizer[7] = {{0.0f, 0.0f},        {0.2617994f, 0.1f},  {0.52359879f, 0.45f}, {0.78539819f, 0.85f},
                                      {1.0471976f, 0.95f}, {1.5533431f, 1.15f}, {1.5707964f, 0.0f}};
static const float DriftRearFriction[10] = {1.1f, 0.95f, 0.87f, 0.77f, 0.67f, 0.6f, 0.51f, 0.43f, 0.37f, 0.34f};
static void rb_resolve_torque(MsimCar *c, const v3 t);
/* NFSC SuspensionRacer::DoDrifting (6f8fa0), normal (race) mode.  The drift-event mode (driver style 2 in
 * game mode 0xc) and the a9e65b / aaa27c switches (.bss, never written) are not reachable from OpenUG2.
 * Deltas from MW: reset only while staging; entry speed / entered flag (+0x1a4 / +0x1a8); the drift ramp
 * (+0x1b4, tires +0x7c per second while steering into the slide); DRIFT_YAW_CONTROL torque indexed by
 * count * |slip| (revolutions); stabiliser + yaw-control torque resolved once (RB vtbl+0x94); rear drift
 * friction table a63a90 over 0..2 at (|yaw| + |yaw rate| * drift) * 0.5 + 4 * |steer into slide|. */
/* x87 thresholds: 30 * 0.44703f and 12 * 0.00277778f (NFSC 9c2480 = 0x3b360b6a) are formed in extended
 * precision before the compare; double holds both products exactly */
#define C_DRIFT_SPEED (30.0 * (double)0.44703001f)
#define C_DRIFT_ANGLE (12.0 * (double)0.0027777799f)
static void susp_drifting_carbon(MsimCar *c, const State *s) {
    float change = 0.0f, yaw, av, steer, dv, cs, rear;
    v3 tq = {0.0f, 0.0f, 0.0f};
    int into;
    if (c->drift_state && (s->flags & 1)) { drift_reset(c); return; }
    switch (c->drift_state) {
    case D_OUT: case D_EXIT: change = -2.0f; break;
    case D_ENTER: case D_IN: change = 8.0f; break;
    default: break;
    }
    c->drift_value = change * s->time + c->drift_value;
    if (!(c->drift_value <= 0.0f)) {
        if (c->drift_value >= 1.0f) {
            c->drift_state = D_IN; c->drift_value = 1.0f;
            if (c->drift_entered != 1) { c->drift_entered = 1; c->drift_entry_speed = s->speed; }
        }
    } else {
        c->drift_state = D_OUT; c->drift_value = 0.0f; c->drift_entered = 0; c->drift_entry_speed = 0.0f;
    }
    if (c->drift_state < D_IN) {
        if ((double)s->speed > C_DRIFT_SPEED && (s->ebrake_input > 0.5f || C_DRIFT_ANGLE < (double)Abs(s->slipangle)))
            c->drift_state = D_ENTER;
    } else {
        float avg = c->steer.input_average.avg;
        if (s->local_angular_vel[1] * s->slipangle < 0.0f && Abs(s->slipangle) <= 0.25f && (double)s->speed > C_DRIFT_SPEED &&
            avg * s->slipangle <= 0.0f && C_DRIFT_ANGLE < (double)Abs(s->slipangle)) {
            c->drift_state = D_IN;
        } else if ((double)s->slipangle * s->steer_input * s->gas_input > C_DRIFT_ANGLE && (double)s->speed > C_DRIFT_SPEED) {
            c->drift_state = D_IN;
        } else if (C_DRIFT_ANGLE < (double)Abs(s->slipangle) * s->gas_input) {
            c->drift_state = D_ENTER;
        } else {
            c->drift_state = D_EXIT;
        }
    }
    if (c->drift_value <= 0.0f) { c->drift_ramp = 0.0f; return; }
    av = s->local_angular_vel[1];
    yaw = s->slipangle * TWO_PI_F;
    steer = s->steer_input;
    if (steer * yaw <= 0.0f) {
        into = 0; c->drift_ramp = 0.0f;
    } else {
        into = 1;
        if (!(c->drift_ramp < 1.0f)) c->drift_ramp = 1.0f;
        else c->drift_ramp = c->s.tires.drift_ramp_rate * s->time + c->drift_ramp;
    }
    dv = c->drift_value;
    if (av * yaw < 0.0f && c->num_on_ground > 1) {
        float m = -(tgraph_value(DriftStabilizer, 7, Abs(yaw)) * s->inertia[1] * dv * av * 4.0f);
        vscale(tq, ST_UP(s), m);
    }
    {
        unsigned n = (unsigned)c->s.tires.n_drift_yaw_control;
        unsigned idx = (unsigned)((double)n * (double)Abs(s->slipangle));   /* x87: fild n * |slip|, ftol */
        float v = idx < n ? c->s.tires.drift_yaw_control[idx] : 0.0f;
        float m = (v * s->inertia[1] * dv * steer) / ((1.0f - c->drift_ramp) * 1.0f + c->drift_ramp);
        if (s->gear != G_REVERSE && (Abs(s->speed) > 30.0f || s->gas_input > 1e-6f)) {
            v3 y; vscale(y, ST_UP(s), m); vadd(tq, y, tq);
        }
    }
    rb_resolve_torque(c, tq);
    cs = into ? Abs(steer) : 0.0f;
    rear = msim_table(DriftRearFriction, 10, 0.0f, 2.0f, cs * 4.0f + (Abs(av) * dv + Abs(yaw)) * 0.5f);
    c->tire[2].drift_friction = rear;
    c->tire[3].drift_friction = rear;
}
static void susp_drifting(MsimCar *c, const State *s) {
    float change = 0.0f;
    if (c->s.game == 1) { susp_drifting_carbon(c, s); return; }
    if (c->drift_state && ((s->flags & 1) || s->driver_style == STYLE_DRAG)) { drift_reset(c); return; }
    switch (c->drift_state) {
    case D_IN: case D_ENTER: change = 8.0f; break;
    case D_OUT: case D_EXIT: change = -2.0f; break;
    default: break;
    }
    c->drift_value += change * s->time;
    if (c->drift_value <= 0.0f) { c->drift_state = D_OUT; c->drift_value = 0.0f; }
    else if (c->drift_value >= 1.0f) { c->drift_state = D_IN; c->drift_value = 1.0f; }
    if (c->drift_state > D_ENTER) {
        float avg = c->steer.input_average.avg;
        if ((s->local_angular_vel[1] * s->slipangle) < 0.0f && Abs(s->slipangle) <= 0.25f && s->speed > MPH2MPS(30.0f) &&
            (avg * s->slipangle) <= 0.0f && Abs(s->slipangle) > DEG2ANGLE(12.0f)) {
            c->drift_state = D_IN;
        } else if (s->gas_input * s->steer_input * s->slipangle > DEG2ANGLE(12.0f) && s->speed > MPH2MPS(30.0f)) {
            c->drift_state = D_IN;
        } else if (s->gas_input * Abs(s->slipangle) > DEG2ANGLE(12.0f)) {
            c->drift_state = D_ENTER;
        } else {
            c->drift_state = D_EXIT;
        }
    } else if (s->speed > MPH2MPS(30.0f) && (s->ebrake_input > 0.5f || Abs(s->slipangle) > DEG2ANGLE(12.0f))) {
        c->drift_state = D_ENTER;
    }
    if (c->drift_value <= 0.0f) return;
    {
        float yaw = ANGLE2RAD(s->slipangle), av = s->local_angular_vel[1], cs = 0.0f, dc, rear;
        /* game breaker recharge: player game-breaker meter, not part of the car sim */
        if ((yaw * av) < 0.0f && c->num_on_ground >= 2) {
            float yc = tgraph_value(DriftStabilizer, 7, Abs(yaw)) * 4.0f;
            v3 m;
            vscale(m, ST_UP(s), (c->drift_value * -av) * yc * s->inertia[1]);
            rb_resolve_torque(c, m);
        }
        if (s->steer_input * yaw > 0.0f) cs = Abs(s->steer_input);
        dc = Abs(yaw) * 0.5f + cs * 4.0f + Abs(av) * 0.5f;
        rear = msim_table(DriftRearFriction, 10, 0.0f, 1.0f, dc * c->drift_value);
        c->tire[2].drift_friction = rear;
        c->tire[3].drift_friction = rear;
    }
}
static int susp_is_drive_wheel(const MsimCar *c, int i) {
    float split = c->s.transmission.torque_split;
    return (i >= 2 && split < 1.0f) || (i < 2 && split > 0.0f);
}
static void susp_tune_wheel_params(MsimCar *c, const State *s) {
    float ebrake = s->ebrake_input, t = s->time;
    float speedmph = MPS2MPH(s->local_vel[2]);
    float car_yaw = ANGLE2RAD(s->slipangle);
    float yawcontrol = c->steer.yaw_control;
    float brake_biased[2], limit, max_slip = 0.0f;
    int i, max_slip_wheel = 0;
    if (ebrake >= 0.5f) {
        yawcontrol -= 20.0f * t;
        if (yawcontrol < 0.5f) yawcontrol = 0.5f;
    } else {
        yawcontrol += 1.0f * t;
        if (yawcontrol > 1.0f) yawcontrol = 1.0f;
    }
    c->steer.yaw_control = yawcontrol;
    brake_biased[0] = s->brake_input; brake_biased[1] = s->brake_input;
    yawcontrol *= (1.0f - c->drift_value);
    limit = susp_yaw_control_limit(c, s->speed);
    if (s->driver_style == STYLE_DRAG && c->s.game != 1) limit = 0.1f;   /* NFSC 6f9e20: no drag limit */
    else if (c->is_player && !c->handling_setting) limit += 2.5f;
    for (i = 0; i < 4; ++i) {
        MsimTire *tr = &c->tire[i];
        float fb = 1.0f;
        if (s->gas_input > 0.8f && s->brake_input > 0.5f && Abs(speedmph) < 10.0f && susp_is_drive_wheel(c, i)) tr->brake = Abs(speedmph) * 0.05f;
        else tr->brake = brake_biased[i >> 1];
        if (i >= 2) {
            float b = ebrake;
            if (ebrake > 0.2f && car_yaw > 0.3f && speedmph < 80.0f) b += 0.5f;
            tr->ebrake = b;
        } else {
            tr->ebrake = 0.0f;
        }
        if (i >= 2) {
            float grade = ST_FWD(s)[1];
            float boost = yaw_friction_boost(car_yaw, tr->ebrake, s->speed, limit, grade) - 1.0f;
            fb = yawcontrol * boost + 1.0f;
        }
        tr->traction_boost *= fb;
        tr->lateral_boost = 1.0f;
        tr->traction_boost *= s->nos_boost * s->shift_boost;
        if (tr->slip > max_slip) { max_slip = tr->slip; max_slip_wheel = i; }
    }
    if ((s->driver_style != STYLE_DRAG || c->s.game == 1) && s->gear == G_FIRST && s->gas_input >= 1.0f)
        burnout_update(c, s->time, MPS2MPH(s->local_vel[2]), max_slip, max_slip_wheel, s->slipangle);
    else
        burnout_reset(c);
    if (s->flags & 1)
        for (i = 0; i < 4; ++i) c->tire[i].traction_boost *= 0.25f;
    susp_drifting(c, s);
}

typedef struct { float angular_vel[2]; int has_traction[2]; float bias, factor, torque_split[2]; } Differential;
static void diff_calc_split(Differential *d, int locked) {
    float av0, av1, comb;
    if (!d->has_traction[0] || !d->has_traction[1] || locked || d->factor <= 0.0f) {
        d->torque_split[0] = d->bias; d->torque_split[1] = 1.0f - d->bias; return;
    }
    av0 = d->angular_vel[0] * (1.0f - d->bias);
    av1 = d->angular_vel[1] * d->bias;
    comb = Abs(av0 + av1);
    if (comb > EPS) {
        d->torque_split[0] = ((1.0f - d->factor) * d->bias) + ((d->factor * Abs(av1)) / comb);
        d->torque_split[1] = ((1.0f - d->factor) * (1.0f - d->bias)) + ((d->factor * Abs(av0)) / comb);
    } else {
        d->torque_split[0] = d->bias; d->torque_split[1] = 1.0f - d->bias;
    }
    d->torque_split[0] = Clamp(d->torque_split[0], 0.0f, 1.0f);
    d->torque_split[1] = Clamp(d->torque_split[1], 0.0f, 1.0f);
}
static void susp_drive_forces(MsimCar *c, const State *s) {
    const MsimTransSpec *tr = &c->s.transmission;
    float drive_torque = c->drive_torque_out;
    Differential center; unsigned axle;
    int carbon = c->s.game == 1;
    memset(&center, 0, sizeof(center));
    if (drive_torque == 0.0f) return;
    center.factor = at(tr->differential, tr->n_differential, 2);
    if (center.factor > 0.0f) {
        center.bias = tr->torque_split;
        center.angular_vel[0] = c->tire[0].av + c->tire[1].av;
        center.angular_vel[1] = c->tire[2].av + c->tire[3].av;
        center.has_traction[0] = tire_on_ground(&c->tire[0]) || tire_on_ground(&c->tire[1]);
        center.has_traction[1] = tire_on_ground(&c->tire[2]) || tire_on_ground(&c->tire[3]);
        diff_calc_split(&center, 0);
    } else {
        center.torque_split[0] = tr->torque_split;
        center.torque_split[1] = 1.0f - center.torque_split[0];
    }
    for (axle = 0; axle < 2; ++axle) {
        float axle_torque = drive_torque * center.torque_split[axle];
        if (Abs(axle_torque) > EPS) {
            Differential d; unsigned i; int locked = 0;
            float fwd_slip = 0.0f, lat_slip = 0.0f, tc[2] = {1.0f, 1.0f}, tb[2] = {1.0f, 1.0f};
            memset(&d, 0, sizeof(d));
            d.bias = 0.5f;
            d.factor = at(tr->differential, tr->n_differential, (int)axle);
            for (i = 0; i < 2; ++i) {
                const MsimTire *t = &c->tire[axle * 2 + i];
                d.angular_vel[i] = t->av;
                d.has_traction[i] = tire_on_ground(t);
                fwd_slip += center.torque_split[axle] * t->slip * 0.5f;
                lat_slip += center.torque_split[axle] * t->lateral_speed * 0.5f;
            }
            if (c->burnout_state & 1) {
                if (carbon) { tb[0] = 2.0f; tb[1] = 2.0f * c->burnout_traction; }   /* NFSC 0x6e04e0 */
                else tb[1] = c->burnout_traction;
                d.bias = c->burnout_traction * 0.5f;
                locked = 1;
            } else if (c->burnout_state & 2) {
                if (carbon) { tb[0] = 2.0f * c->burnout_traction; tb[1] = 2.0f; }
                else tb[0] = c->burnout_traction;
                d.bias = 1.0f - c->burnout_traction * 0.5f;
                locked = 1;
            } else {
                float dls = lat_slip - s->local_vel[0];
                if (dls * s->steer_input > 0.0f && axle_torque * fwd_slip > 0.0f) {
                    float dfs = fwd_slip - s->local_vel[2];
                    float lim = Ramp(dfs, 1.0f, 20.0f);
                    if (lim > 0.0f) {
                        float angle = Abs(s->steer_input * ANGLE2DEG(Atan2a(dls, Abs(dfs))));
                        lim *= Ramp(angle, 1.0f, 16.0f);
                        if (lim > 0.0f) {
                            if (dls > 0.0f) {
                                tc[1] = 1.0f - lim; tc[0] = 1.0f - lim * 0.5f; tb[0] = lim + 1.0f;
                            } else {
                                tc[0] = 1.0f - lim; tc[1] = 1.0f - lim * 0.5f; tb[1] = lim + 1.0f;
                            }
                        }
                    }
                }
            }
            diff_calc_split(&d, locked);
            for (i = 0; i < 2; ++i) {
                MsimTire *t = &c->tire[axle * 2 + i];
                if (tire_on_ground(t)) {
                    tire_apply_drive(t, axle_torque * d.torque_split[i] * tc[i]);
                    t->traction_boost *= tb[i];
                }
            }
        }
    }
}

static void rb_modify_y(MsimCar *c, float off) { c->pos[1] += off; }
static void susp_wheel_forces(MsimCar *c, State *s) {
    const MsimChassisSpec *ch = &c->s.chassis;
    const float dT = s->time;
    v3 steerR, steerL; const float *vFwd, *vUp;
    float shock[2], ext[2], valving[2], digression[2], spring_k[2], sway_k[2], travel[2], rh[2], prog[2], sway[4];
    float maxDelta = 0.0f, time = c->sim_time, mass = s->mass;
    float normals[4][3];
    unsigned wheels = 0, i; int resolve = 0;
    int carbon = c->s.game == 1;
    int launch_cut = carbon && s->speed < 2.0f && s->gas_input > 0.999999f && s->brake_input < 1e-6f && s->ebrake_input < 1e-6f &&
                     s->gear > G_NEUTRAL;
    susp_steering(c, s, steerR, steerL);
    susp_tune_wheel_params(c, s);
    vFwd = ST_FWD(s); vUp = ST_UP(s);
    for (i = 0; i < 2; ++i) {
        shock[i] = LBIN2NM(ch->shock_stiffness[i]);
        ext[i] = LBIN2NM(ch->shock_ext_stiffness[i]);
        valving[i] = INCH2METERS(ch->shock_valving[i]);
        digression[i] = 1.0f - ch->shock_digression[i];
        spring_k[i] = LBIN2NM(ch->spring_stiffness[i]);
        sway_k[i] = LBIN2NM(ch->swaybar_stiffness[i]);
        travel[i] = INCH2METERS(ch->travel[i]);
        rh[i] = INCH2METERS(ch->ride_height[i] + 0.0f);
        prog[i] = ch->spring_progression[i];
    }
    /* Sway, contact and spring/damper maths follow the retail x87 rounding (53-bit precision, MW 0x6aa1ee..
     * 0x6aaac5): values stay in registers and are rounded to float only where the exe stores them. */
    sway[0] = (float)(((double)c->tire[0].compression - (double)c->tire[1].compression) *
                      ((double)ch->swaybar_stiffness[0] * (double)175.1268f));
    sway[1] = -sway[0];
    sway[2] = (float)(((double)c->tire[2].compression - (double)c->tire[3].compression) * (double)sway_k[1]);
    sway[3] = -sway[2];
    vcpy(normals[0], steerL); vcpy(normals[1], steerR); vcpy(normals[2], vFwd); vcpy(normals[3], vFwd);
    for (i = 0; i < 4; ++i) {
        int axle = (int)i / 2;
        MsimTire *w = &c->tire[i];
        v3 gn, fn, lat;
        float pen, upf, oldC, newC, maxC;
        double upr, upness, nc;
        wheel_update_position(c, w, s->angular_vel, s->linear_vel, s->matrix, s->world_cog, s->time, w->radius, s->dimension[1] * 2.0f);
        vset(gn, w->normal[0], w->normal[1], w->normal[2]);
        vcpy(fn, normals[i]);
        vcross(lat, gn, fn); vunit_x87(lat, lat);
        pen = w->normal[3];
        upr = ((double)gn[1] * vUp[1] + (double)gn[2] * vUp[2]) + (double)gn[0] * vUp[0];
        upf = (float)upr;
        upness = upr >= 1.0 ? 1.0 : (upf >= 0.0f ? (double)upf : 0.0);
        oldC = w->compression;
        nc = upness * rh[axle] + pen;
        maxC = travel[axle];
        if (w->compression == 0.0f) { double d = nc - maxC; maxDelta = (float)((double)maxDelta > d ? (double)maxDelta : d); }
        if (!(nc > 0.0)) nc = 0.0;
        newC = (float)nc;
        if (nc > maxC) {
            double d = nc - maxC;
            maxDelta = (float)((double)maxDelta > d ? (double)maxDelta : d);
            newC = maxC;
            w->bottom_out_time = time;
        }
        if (newC > 0.0f && upness > (double)0.2f) {   /* VehicleSystem::ENABLE_ROLL_STOPS_THRESHOLD */
            float inv = (float)(1.0 / (double)dT), risef, spring, load, xs, zs, tf;
            double rise, damp, sf, d2, maxtr, cl;
            v3 vf, c1, cc, df, lf, f;
            ++wheels;
            rise = ((double)newC - (double)oldC) * (double)inv;
            risef = (float)rise;
            spring = (float)((((double)newC * prog[axle] + 1.0) * (double)spring_k[axle]) * (double)newC);
            if (valving[axle] > EPS && digression[axle] < 1.0f) {
                double ar = rise < 0.0 ? -rise : rise; float arf = (float)ar, v = valving[axle];
                if (ar > (double)v) {
                    double dg = pow((double)arf / (double)v, (double)digression[axle]) * (double)v;
                    rise = risef > 0.0f ? dg : -dg;
                }
            }
            damp = rise > 0.0 ? rise * (double)shock[axle] : rise * (double)ext[axle];
            if (damp > ((double)mass * (double)ch->shock_blowout) * (double)9.81f) damp = 0.0;
            sf = (damp + (double)sway[i]) + (double)spring;
            if (!(sf > 0.0)) sf = 0.0;
            vf[0] = (float)((double)vUp[0] * sf); vf[1] = (float)((double)vUp[1] * sf); vf[2] = (float)((double)vUp[2] * sf);
            vcross(c1, fn, gn);
            vcross_x87(cc, c1, fn);
            d2 = (((double)cc[2] * gn[2] + (double)cc[1] * gn[1]) + (double)cc[0] * gn[0]) * 4.0 - 3.0;
            if (!(d2 > (double)0.3f)) d2 = (double)0.3f;
            load = (float)(sf * d2);
            xs = (float)(((double)lat[1] * w->velocity[1] + (double)lat[0] * w->velocity[0]) + (double)lat[2] * w->velocity[2]);
            zs = (float)(((double)fn[2] * w->velocity[2] + (double)fn[0] * w->velocity[0]) + (double)fn[1] * w->velocity[1]);
            tf = tire_update_loaded(w, &c->s.tires, &c->s.brakes, xs, zs, s->speed, load, s->time, carbon, launch_cut);
            maxtr = ((double)inv * (double)xs) * ((double)mass * 0.25);
            if (maxtr < 0.0) maxtr = -maxtr;
            cl = (double)tf >= maxtr ? maxtr : (double)tf;
            if (cl < (double)(float)-maxtr) cl = (double)(float)-maxtr;
            lf[0] = (float)((double)lat[0] * cl); lf[1] = (float)((double)lat[1] * cl); lf[2] = (float)((double)lat[2] * cl);
            vcross_x87(df, lat, gn); vunit_x87(df, df);
            f[0] = (float)(((double)df[0] * w->longitude_force + (double)lf[0]) + (double)vf[0]);
            f[1] = (float)(((double)lf[1] + (double)(float)((double)df[1] * w->longitude_force)) + (double)vf[1]);
            f[2] = (float)((double)(float)((double)lf[2] + (double)(float)((double)df[2] * w->longitude_force)) + (double)vf[2]);
            vcpy(w->force, f);
            resolve = 1;
        } else {
            vset(w->force, 0, 0, 0);
            tire_update_free(w, &c->s.brakes, dT);
        }
        if (newC == 0.0f) w->air_time += dT;
        else w->air_time = 0.0f;
        w->compression = fmaxf_(newC, 0.0f);
    }
    if (resolve) {
        v3 tt = {0, 0, 0}, tf = {0, 0, 0};
        for (i = 0; i < 4; ++i) {
            /* Rounding follows the retail x87 code (53-bit precision, MW 0x6aabd0): the contact point and
             * the arm x force products are evaluated in registers and rounded to float only where the exe
             * stores them.  Positions are hundreds of metres from the origin, so one float rounding of
             * the point moves the pitch / yaw torque by ~1 Nm per wheel. */
            MsimTire *w = &c->tire[i];
            const float (*m)[4] = (const float (*)[4])s->matrix;
            double fx = w->force[0], fy = w->force[1], fz = w->force[2];
            float lx = w->local_arm[0], lz = w->local_arm[2], ly, rx, rzc;
            double ry, rz;
            ly = (float)(((double)w->local_arm[1] + (double)w->compression) - (double)rh[i / 2u]);
            w->position[0] = (float)((((double)lz * m[2][0] + (double)ly * m[1][0]) + (double)lx * m[0][0]) + (double)m[3][0]);
            w->position[1] = (float)((((double)ly * m[1][1] + (double)lz * m[2][1]) + (double)lx * m[0][1]) + (double)m[3][1]);
            w->position[2] = (float)((((double)lz * m[2][2] + (double)ly * m[1][2]) + (double)lx * m[0][2]) + (double)m[3][2]);
            rzc = (float)((double)w->position[2] - (double)s->world_cog[2]);
            rx = (float)(((double)w->position[0] - (double)s->world_cog[0]) - (double)m[3][0]);
            ry = ((double)w->position[1] - (double)s->world_cog[1]) - (double)m[3][1];
            rz = (double)rzc - (double)m[3][2];
            tt[0] += (float)(ry * fz - rz * fy);
            tt[1] += (float)(rz * fx - (double)rx * fz);
            tt[2] += (float)((double)rx * fy - ry * fx);
            vadd(tf, tf, w->force);
        }
        if (!carbon) {
            /* MW 0x6aad9a: yaw and the damping delta stay in registers */
            double yaw = ((double)tt[2] * ST_UP(s)[2] + (double)tt[1] * ST_UP(s)[1]) + (double)tt[0] * ST_UP(s)[0];
            double counter = yaw * c->s.tires.yaw_speed, d;
            if (s->driver_style == STYLE_DRAG) counter *= (double)1.6f;
            d = counter - yaw;
            tt[0] = (float)(d * ST_UP(s)[0] + tt[0]);
            tt[1] = (float)(d * ST_UP(s)[1] + tt[1]);
            tt[2] = (float)(d * ST_UP(s)[2] + tt[2]);
        } else {   /* Carbon NFSC 0x6fb131: per-axis damping, no drag 1.6; x87 register use of the exe */
            const float *R = ST_RIGHT(s), *U = ST_UP(s), *Fw = ST_FWD(s);
            double pd = ((double)tt[2] * R[2] + (double)tt[1] * R[1]) + (double)tt[0] * R[0];
            float p = (float)pd;
            double pk = (double)p * (pd <= 0.0 ? ch->squat_speed : ch->dive_speed);
            double yd = ((double)tt[2] * U[2] + (double)tt[1] * U[1]) + (double)tt[0] * U[0];
            double rd = ((double)tt[2] * Fw[2] + (double)tt[1] * Fw[1]) + (double)tt[0] * Fw[0];
            float rf = (float)rd, rr = (float)(rd * ch->roll_speed), dpf;
            double dp = pk - (double)p, dy = yd * c->s.tires.yaw_speed - yd, t0, dr;
            tt[0] = (float)(dp * R[0] + tt[0]); tt[1] = (float)(dp * R[1] + tt[1]); tt[2] = (float)(dp * R[2] + tt[2]);
            t0 = dy * U[0] + tt[0];
            tt[1] = (float)(dy * U[1] + tt[1]); tt[2] = (float)(dy * U[2] + tt[2]);
            dr = (double)rr - (double)rf; dpf = (float)dr;
            tt[0] = (float)(dr * Fw[0] + t0);
            tt[1] = (float)((double)dpf * Fw[1] + tt[1]); tt[2] = (float)((double)dpf * Fw[2] + tt[2]);
        }
        rb_resolve(c, tf, tt);
    }
    if (maxDelta > 0.0f) {
        for (i = 0; i < 4; ++i) c->tire[i].position[1] += maxDelta;
        rb_modify_y(c, maxDelta);
    }
    if (wheels != 0 && !c->num_on_ground) {
        s->local_angular_vel[2] *= 0.5f;
        s->local_angular_vel[1] *= 0.5f;
        vrot(s->angular_vel, s->local_angular_vel, s->matrix);
        rb_set_angular_velocity(c, s->angular_vel);
    }
    c->num_on_ground = (int)wheels;
}

static void susp_simulate(MsimCar *c, float dT) {
    State st; int i;
    float max_slip, grip, traction;
    chassis_set_cog(c, 0.0f, 0.0f);
    chassis_compute_state(c, dT, &st);
    c->steer.collision_timer = fmaxf_(c->steer.collision_timer - st.time, 0.0f);
    c->game_breaker = 0.0f;   /* IPlayer::InGameBreaker: speedbreaker not modelled (always off) */
    max_slip = chassis_max_slip(&st, c->s.game);
    grip = chassis_grip_scale(&st, c->s.game);
    traction = chassis_traction_scale(&st, c->s.game);
    /* perfect launch: drag-race only (0) */
    for (i = 0; i < 4; ++i) tire_begin_frame(&c->tire[i], max_slip, grip, traction, Lerp(0.15f, 1.0f, c->game_breaker));
    chassis_aero(c, &st, 1.0f - c->game_breaker * 0.75f, st.driver_style == STYLE_DRAG && c->s.game != 1 ? 1.5f : 1.0f,  /* NFSC 703a70: aero 1.0 */
                 c->tire[0].local_arm[2], c->tire[2].local_arm[2]);
    susp_drive_forces(c, &st);
    susp_wheel_forces(c, &st);
    for (i = 0; i < 4; ++i) wheel_update_time(&c->tire[i], dT);
    c->steer.wall_nose_turn = 0.0f;
    c->steer.wall_side_turn = 0.0f;
    chassis_tire_heat(c, &st);
    chassis_jump_stabilizer(c, &st);
    chassis_sleep(c, &st);
}

/* GetWheelAngularVelocity (SuspensionRacer) */
static float susp_wheel_av(const MsimCar *c, int i) {
    const MsimTire *t = &c->tire[i];
    if (t->brake_locked) return 0.0f;
    if (!tire_on_ground(t) || !tire_slipping(t)) return t->av;
    return t->road_speed / t->radius;
}

/* ================================================================ RigidBody / RBVehicle */
#define RB_STATUS_DRAG 0x20
#define RB_STATUS_ANGDRAG 0x800
static void rb_inv_world_tensor(MsimCar *c) {        /* Inertia::Tensor::GetInverseWorldTensor */
    float D[4][4], O[4][4], OT[4][4], tmp[4][4]; int i, j;
    memset(D, 0, sizeof(D));
    for (i = 0; i < 3; ++i) { float x = c->inertia[i]; D[i][i] = x > 1e-6f ? 1.0f / x : x; }
    D[3][3] = 1.0f;
    memcpy(O, c->mat, sizeof(O));
    for (i = 0; i < 4; ++i) for (j = 0; j < 4; ++j) OT[i][j] = O[j][i];
    m4mul(tmp, D, O);
    m4mul(c->inv_world_tensor, OT, tmp);
}
static void rb_set_orientation_q(MsimCar *c, const float q[4]) {
    memcpy(c->orient, q, sizeof(c->orient));
    quattom4(c->orient, c->mat);
    rb_inv_world_tensor(c);
}
static void rb_resolve(MsimCar *c, const v3 f, const v3 t) {
    if (c->state != 2) {
        c->state = 0; c->status |= 0x40;
        vadd(c->force, f, c->force);
        vadd(c->torque, t, c->torque);
    }
}
static void rb_resolve_torque(MsimCar *c, const v3 t) {
    if (c->state != 2) { c->state = 0; c->status |= 0x40; vadd(c->torque, t, c->torque); }
}
static void rb_resolve_force(MsimCar *c, const v3 f) {
    if (c->state != 2) { c->state = 0; c->status |= 0x40; vadd(c->force, f, c->force); }
}
static void rb_resolve_force_at(MsimCar *c, const v3 f, const v3 p) {   /* ResolveForce(force, p) */
    if (c->state != 2) {
        v3 cg, r, t;
        c->state = 0; c->status |= 0x40;
        vadd(c->force, f, c->force);
        vrot(cg, c->cog, c->mat); vadd(cg, cg, c->pos);
        vsub(r, p, cg);
        vcross(t, r, f);
        vadd(c->torque, t, c->torque);
    }
}
static void rb_damp(MsimCar *c, float amount) {
    float s = 1.0f - amount;
    vscale(c->lin_vel, c->lin_vel, s); vscale(c->ang_vel, c->ang_vel, s);
    vscale(c->force, c->force, s); vscale(c->torque, c->torque, s);
}
static void rb_do_integration(MsimCar *c, float dT) {
    v3 cg0, cg1;
    int i;
    if (c->state != 0) { vset(c->lin_vel, 0, 0, 0); vset(c->ang_vel, 0, 0, 0); return; }
    vrot(cg0, c->cog, c->mat);
    vscaleadd(c->lin_vel, c->force, dT * c->oom, c->lin_vel);
    vscale(c->torque, c->torque, dT);
    vscaleadd(c->pos, c->lin_vel, dT, c->pos);
    vrot(c->torque, c->torque, c->inv_world_tensor);   /* in place, as SPEED.EXE 0x6979af */
    vadd(c->ang_vel, c->ang_vel, c->torque);
    for (i = 0; i < 3; ++i) {
        c->lin_vel[i] = Clamp(c->lin_vel[i], -300.0f, 300.0f);
        c->ang_vel[i] = Clamp(c->ang_vel[i], -30.0f, 30.0f);
    }
    if (vlensq(c->ang_vel) != 0.0f) {
        float a[4], q[4], tmp[4], l;
        a[0] = c->ang_vel[0] * dT; a[1] = c->ang_vel[1] * dT; a[2] = c->ang_vel[2] * dT; a[3] = 0.0f;
        memcpy(q, c->orient, sizeof(q));
        tmp[0] = a[1] * q[2] - a[2] * q[1] + a[3] * q[0] + a[0] * q[3];
        tmp[1] = a[2] * q[0] - a[0] * q[2] + a[3] * q[1] + a[1] * q[3];
        tmp[2] = a[0] * q[1] - a[1] * q[0] + a[3] * q[2] + a[2] * q[3];
        tmp[3] = a[3] * q[3] - (a[0] * q[0] + a[1] * q[1] + a[2] * q[2]);
        for (i = 0; i < 4; ++i) q[i] = tmp[i] * 0.5f + q[i];
        l = 1.0f / sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (i = 0; i < 4; ++i) q[i] *= l;
        memcpy(c->orient, q, sizeof(q));
        quattom4(c->orient, c->mat);
    }
    rb_inv_world_tensor(c);
    vrot(cg1, c->cog, c->mat);
    vsub(cg0, cg0, cg1);
    vadd(c->pos, c->pos, cg0);
}
static void rb_update_collider(MsimCar *c) {          /* WWorldPos::Update at the body origin */
    ground_query(c, c->pos, c->ground_normal, 0);
}
static void rb_drag_vec(v3 out, const v3 vel, const v3 C, const v3 A, float q) {   /* struct Drag */
    float speed = vlen(vel);
    out[0] = vel[0] * A[0] * C[0]; out[1] = vel[1] * A[1] * C[1]; out[2] = vel[2] * A[2] * C[2];
    vscale(out, out, -0.5f * speed * q);
}
static void rb_do_drag(MsimCar *c) {
    const float *d = c->dim;
    if (c->status & RB_STATUS_ANGDRAG) {
        v3 av, cs, dr;
        rb_world_to_local(c, av, c->ang_vel);
        cs[0] = d[0] * 4.0f * sqrtf(d[1] * d[1] + d[2] * d[2]);
        cs[1] = d[1] * 4.0f * sqrtf(d[0] * d[0] + d[2] * d[2]);
        cs[2] = d[2] * 4.0f * sqrtf(d[0] * d[0] + d[1] * d[1]);
        rb_drag_vec(dr, av, c->s.body.drag_angular, cs, 1.225f);
        vrot(dr, dr, c->mat);
        rb_resolve_torque(c, dr);
    }
    if (c->status & RB_STATUS_DRAG) {
        v3 v, area, dr;
        area[0] = d[0] * d[0] * 4.0f; area[1] = d[1] * d[1] * 4.0f; area[2] = d[2] * d[2] * 4.0f;
        rb_world_to_local(c, v, c->lin_vel);
        rb_drag_vec(dr, v, c->s.body.drag, area, 1.225f);
        vrot(dr, dr, c->mat);
        rb_resolve_force(c, dr);
    }
}
static int rb_should_sleep(const MsimCar *c) {        /* RBVehicle::ShouldSleep (not animating, dead-on-wheels 0) */
    if (c->had_collision) return 0;
    if (c->num_on_ground != 0) return 0;
    return (vlen(c->lin_vel) + vlen(c->ang_vel) * c->radius) < c->s.body.sleep_velocity && c->levers_in_contact > 2;
}
static void rb_begin_frame(MsimCar *c, float dT) {    /* RBVehicle::OnBeginFrame */
    int staging = c->staging && c->state != 2;
    v3 pos0;
    vcpy(pos0, c->pos);
    if (c->state != 2) rb_do_integration(c, dT);
    vset(c->force, 0, 0, 0);
    vset(c->torque, 0, 0, 0);
    if (c->state == 0) c->force[1] += c->s.body.gravity * c->mass;
    if (staging) {
        v3 av, lv;
        rb_world_to_local(c, lv, c->lin_vel);
        rb_world_to_local(c, av, c->ang_vel);
        lv[0] = 0.0f; lv[2] = 0.0f; av[1] = 0.0f;
        pos0[1] = c->pos[1];
        vrot(lv, lv, c->mat); vrot(av, av, c->mat);
        vcpy(c->pos, pos0); vcpy(c->ang_vel, av); vcpy(c->lin_vel, lv);
    }
}
static void rb_end_frame(MsimCar *c) {                /* RigidBody::OnEndFrame (no world collision) */
    if (c->state == 0) {
        rb_update_collider(c);
        rb_do_drag(c);
        if (rb_should_sleep(c)) c->state = 1;
    } else {
        rb_update_collider(c);
    }
}

/* ================================================================ EngineRacer */
enum { CL_ENGAGED = 0, CL_ENGAGING = 1, CL_DISENGAGED = 2 };
enum { SP_NONE = 0, SP_DOWN = 1, SP_UP = 2, SP_PERFECT = 4, SP_MISS = 5 };
#define SHIFT_STATUS_NONE 0
#define SHIFT_STATUS_NORMAL 1
static void clutch_disengage(MsimCar *c) { if (c->clutch_state == CL_ENGAGED) c->clutch_state = CL_DISENGAGED; }
static void clutch_engage(MsimCar *c, float t) {
    if (c->clutch_state == CL_DISENGAGED) {
        c->clutch_state = t > 0.0f ? CL_ENGAGING : CL_ENGAGED;
        c->clutch_time = t; c->clutch_engage_time = t;
    }
}
static void clutch_reset(MsimCar *c) { c->clutch_state = CL_ENGAGED; c->clutch_time = 0.0f; }
static float clutch_update(MsimCar *c, float dT) {
    if (c->clutch_time > 0.0f) {
        c->clutch_time -= dT;
        if (c->clutch_time <= 0.0f && c->clutch_state == CL_ENGAGING) c->clutch_state = CL_ENGAGED;
    }
    switch (c->clutch_state) {
    case CL_DISENGAGED: return 0.25f;
    case CL_ENGAGING: return 1.0f - Ramp(c->clutch_time, 0.0f, c->clutch_engage_time) * 0.75f;
    default: return 1.0f;
    }
}
static int eng_num_ratios(const MsimCar *c) { return c->s.transmission.n_gear_ratio; }
static int eng_top_gear(const MsimCar *c) { return eng_num_ratios(c) - 1; }
static int eng_rwd(const MsimCar *c) { return c->s.transmission.torque_split < 1.0f; }
static int eng_fwd(const MsimCar *c) { return c->s.transmission.torque_split > 0.0f; }
static int eng_gear_changing(const MsimCar *c) { return c->shift_timer > 0.0f; }
static int eng_has_nos(const MsimCar *c) { return c->s.nos.nos_capacity > 0.0f && c->s.nos.torque_boost > 0.0f; }
static float eng_ratio_change(const MsimCar *c, int from, int to) {
    float r1 = GEAR_RATIO(c, from), r2 = GEAR_RATIO(c, to);
    return (r1 > 0.0f && r2 > EPS) ? r1 / r2 : 0.0f;
}
static float eng_torque_nm(const MsimCar *c, float rpm) {      /* GetEngineTorque */
    /* MW 0x691d40: torque * 1.3558 * (1 + boost) in registers, stored once, then * NOS */
    float r = (float)(((double)c->induction_boost + 1.0) * (engine_torque_ftlb_x87(&c->s.engine, rpm) * (double)FTLB2NM(1.0f)));
    r *= c->nos_boost;
    return r;
}
static double eng_braking_torque(const MsimCar *c, float et, float rpm) {
    /* MW 0x6a0910: the load is stored as float, the result -(et * load) stays in a register */
    const MsimEngineSpec *e = &c->s.engine;
    unsigned n = (unsigned)e->n_engine_braking;
    if (n > 1) {
        float ratio; unsigned idx = interp_index((int)n - 1, Clamp(rpm, e->idle, e->red_line), e->idle, e->max_rpm, &ratio);
        float base = at(e->engine_braking, e->n_engine_braking, (int)idx);
        unsigned i2 = (n - 1) < idx + 1 ? (n - 1) : idx + 1;
        float step = at(e->engine_braking, e->n_engine_braking, (int)i2);
        float load = (float)(((double)step - (double)base) * ratio + base);
        return -((double)Clamp(load, 0.0f, 1.0f) * et);
    }
    return -((double)et * at(e->engine_braking, e->n_engine_braking, 0));
}
static float eng_shift_point(const MsimCar *c, int from, int to) {
    if (from <= G_REVERSE) return 0.0f;
    if (to <= G_NEUTRAL) return 0.0f;
    if (to > from) return c->shift_up[from];
    if (to < from) return c->shift_down[from];
    return 0.0f;
}
static float eng_guess_rpm(const MsimCar *c, float speed, int gear) {
    const MsimEngineSpec *e = &c->s.engine;
    float wr = msim_wheel_diameter(&c->s.tires, 0) * 0.5f, wf = msim_wheel_diameter(&c->s.tires, 1) * 0.5f;
    float avg = (wr + wf) * 0.5f, dw, max_w, min_w, tgr, av;
    if (avg <= 0.0f) return e->idle;
    dw = Abs(speed) / avg;
    max_w = RPM2RPS(e->red_line); min_w = RPM2RPS(e->idle);
    tgr = c->s.transmission.final_gear * GEAR_RATIO(c, gear);
    av = RPS2RPM(min_w + dw * tgr * (max_w - min_w) / max_w);
    return Clamp(av, e->idle, e->red_line);
}
static int eng_guess_gear(const MsimCar *c, float speed) {
    int i, result = G_FIRST;
    if (speed < 0.0f) return G_REVERSE;
    for (i = G_FIRST; i < eng_top_gear(c); ++i) {
        float shift_at = eng_shift_point(c, i, i + 1);
        float r = eng_guess_rpm(c, speed, i);
        if (r <= shift_at) break;
        result = i + 1;
    }
    return result;
}
/* Physics::Info::MaxInductedTorque / MaxInductedPower (SPEED.EXE 0x66c180 / 0x66bfa0) */
static float info_max_inducted_torque(const MsimEngineSpec *e, const MsimInductionSpec *ind, float *atrpm) {
    int n = e->n_torque, i; float rpm, step, maxt = 0.0f;
    if (n <= 1) { *atrpm = e->idle; return 0.0f; }
    rpm = e->idle; step = (e->max_rpm - e->idle) / (float)(n - 1);
    *atrpm = e->idle;
    for (i = 0; i < n; ++i) {
        float t = (msim_induction_boost(e, ind, rpm, 1.0f, 0) + 1.0f) * e->torque[i];
        if (t > maxt) { maxt = t; *atrpm = rpm; }
        rpm += step;
    }
    *atrpm = Clamp(*atrpm, e->idle, e->red_line);
    return maxt;
}
static float info_max_inducted_power(const MsimEngineSpec *e, const MsimInductionSpec *ind) {
    int n = e->n_torque, i; float rpm, step, maxhp = 0.0f;
    if (n <= 1) return 0.0f;
    rpm = e->idle; step = (e->max_rpm - e->idle) / (float)(n - 1);
    for (i = 0; i < n; ++i) {
        float hp = (msim_induction_boost(e, ind, rpm, 1.0f, 0) + 1.0f) * e->torque[i] * rpm * 0.00019040366169065237f;
        if (hp > maxhp) maxhp = hp;
        rpm += step;
    }
    return maxhp;
}
static void eng_calc_shift_points(MsimCar *c) {
    info_shift_points(&c->s.transmission, &c->s.engine, &c->s.induction, c->shift_up, c->shift_down, 10);
    c->peak_torque = FTLB2NM(info_max_inducted_torque(&c->s.engine, &c->s.induction, &c->peak_torque_rpm));
    c->max_hp = info_max_inducted_power(&c->s.engine, &c->s.induction);
}
static void eng_reset(MsimCar *c) {
    const MsimEngineSpec *e = &c->s.engine;
    c->drive_torque_out = 0.0f;
    c->eng_av = RPM2RPS(e->idle);
    c->eng_aa = 0.0f;
    c->rpm = e->idle;
    c->trans_v = 0.0f;
    clutch_reset(c);
    c->shift_timer = 0.0f; c->spool = 0.0f; c->psi = 0.0f; c->induction_boost = 0.0f;
    c->shift_status = SHIFT_STATUS_NONE; c->shift_potential = SP_NONE;
    c->gear = G_FIRST;
    c->nos_engaged = 0.0f; c->clutch_rpm_diff = 0.0f; c->throttle = 0.0f; c->nos_boost = 1.0f; c->sport_shifting = 0.0f;
    eng_calc_shift_points(c);
}
static float info_speedometer(const MsimCar *c, float rpm, int gear);
static float engine_max_speedometer(const MsimCar *c) {
    int n = eng_num_ratios(c);
    if (n > 0) {
        float limiter = MPH2MPS(at(c->s.engine.speed_limiter, c->s.engine.n_speed_limiter, 0));
        float mx = info_speedometer(c, c->s.engine.red_line, n - 1);
        return limiter > 0.0f ? fminf_(mx, limiter) : mx;
    }
    return 0.0f;
}
static float eng_speedometer(const MsimCar *c) { return info_speedometer(c, RPS2RPM(c->trans_v), c->gear); }
static int eng_find_shift_potential(const MsimCar *c, int gear, float rpm) {
    float up, down, lower;
    if (gear <= G_NEUTRAL) return SP_NONE;
    up = c->shift_up[gear]; down = c->shift_down[gear];
    lower = GEAR_RATIO(c, gear - 1);
    if (gear != G_FIRST && lower > 0.0f) {
        float lower_up = ((c->shift_up[gear - 1] * GEAR_RATIO(c, gear)) / lower) - 200.0f;
        float off = Lerp(c->s.engine.idle, down, 0.65f);
        down = Lerp(off, down, c->throttle);
        down = fminf_(down, lower_up);
    }
    if (rpm >= up && gear < eng_top_gear(c)) return SP_UP;
    if (rpm <= down && gear > G_FIRST) return SP_DOWN;
    return SP_NONE;
}
static int eng_on_gear_change(MsimCar *c, int gear) {
    if (gear >= eng_num_ratios(c)) return SHIFT_STATUS_NONE;
    if (gear != c->gear && gear >= G_REVERSE) {
        float delay = c->s.transmission.shift_speed * GEAR_RATIO(c, gear);
        c->shift_timer = gear < c->gear ? delay * 0.25f : delay;
        c->gear = gear;
        clutch_disengage(c);
        return SHIFT_STATUS_NORMAL;
    }
    return SHIFT_STATUS_NONE;
}
static int eng_do_gear_change(MsimCar *c, int gear) {
    int prev = c->gear, st;
    if (gear > eng_top_gear(c)) return 0;
    if (gear < G_REVERSE) return 0;
    st = eng_on_gear_change(c, gear);
    if (st != SHIFT_STATUS_NONE) {
        c->shift_status = st;
        c->shift_potential = SP_NONE;
        c->gear_changes++;
        c->last_shift_dir = gear > prev ? 1 : -1;
        return 1;
    }
    return 0;
}
static int eng_sport_shift(MsimCar *c, int gear) {
    if (gear == c->gear || gear <= G_NEUTRAL || eng_gear_changing(c)) return 0;
    if (gear > c->gear && c->shift_potential == SP_DOWN) return 0;
    if (gear < c->gear && c->shift_potential == SP_UP) return 0;
    if (eng_do_gear_change(c, gear)) { c->sport_shifting = 1.25f; return 1; }
    return 0;
}
static void eng_auto_shift(MsimCar *c) {
    if (c->gear == G_REVERSE || c->shift_timer > 0.0f || c->staging || c->sport_shifting > 0.0f) return;
    if (c->gear == G_NEUTRAL) { c->gear = G_FIRST; return; }
    switch (c->shift_potential) {
    case SP_DOWN: {
        int next = c->gear - 1;
        if (next > G_FIRST) {
            float cur = RPS2RPM(c->trans_v);
            float rpm = cur * eng_ratio_change(c, next, c->gear);
            while (next > G_FIRST && eng_find_shift_potential(c, next, rpm) == SP_DOWN) {
                --next;
                rpm = cur * eng_ratio_change(c, next, c->gear);
            }
        }
        eng_do_gear_change(c, next);
        break;
    }
    case SP_UP: case SP_PERFECT: case SP_MISS: {
        int ok = 1, i;
        for (i = 0; i < 4; ++i) ok &= (tire_on_ground(&c->tire[i]) && c->tire[i].slip < 4.0f);
        if (ok) eng_do_gear_change(c, c->gear + 1);
        break;
    }
    default: break;
    }
}
static double susp_wheel_av_x87(const MsimCar *c, int i) {     /* the slipping case stays in a register */
    const MsimTire *t = &c->tire[i];
    if (t->brake_locked) return 0.0;
    if (!tire_on_ground(t) || !tire_slipping(t)) return t->av;
    return (double)t->road_speed / (double)t->radius;
}
static float eng_diff_av(const MsimCar *c, int locked) {      /* GetDifferentialAngularVelocity, MW 0x692140 */
    float into = 0.0f; int rev = c->gear == G_REVERSE;
    /* x87: the second wheel's value is added unrounded to the first (stored) one */
    if (eng_fwd(c)) {
        double w = ((double)(float)susp_wheel_av_x87(c, 1) + susp_wheel_av_x87(c, 0)) * 0.5;
        if (!locked) { if (fabs(w) > 0.0) into = (float)w; }
        else into = (float)(rev ? (w < 0.0 ? w : 0.0) : (w > 0.0 ? w : 0.0));
    }
    if (eng_rwd(c)) {
        double w = ((double)(float)susp_wheel_av_x87(c, 3) + susp_wheel_av_x87(c, 2)) * 0.5;
        if (!locked) { if (fabs(w) > fabs((double)into)) into = (float)w; }
        else into = (float)(rev ? (w < into ? w : into) : (w > into ? w : into));
    }
    return into;
}
static float eng_drive_wheel_slippage(const MsimCar *c) {
    float r = 0.0f; int n = 0;
    if (eng_rwd(c)) { n += 2; r += c->tire[2].slip + c->tire[3].slip; }
    if (eng_fwd(c)) { n += 2; r += c->tire[0].slip + c->tire[1].slip; }
    return r / (float)n;
}
static void eng_set_diff_av(MsimCar *c, float w) {
    float cur = eng_diff_av(c, 0), diff = w - cur;
    float speed = MPS2MPH(c->abs_speed);
    int lock = speed < 40.0f;
    if (eng_rwd(c)) {
        float w1, w2;
        if (!tire_on_ground(&c->tire[2]) && !tire_on_ground(&c->tire[3])) lock = 1;
        w1 = susp_wheel_av(c, 2); w2 = susp_wheel_av(c, 3);
        if (lock) w2 = w1 = (w1 + w2) * 0.5f;
        c->tire[2].av = w1 + diff; c->tire[3].av = w2 + diff;
    }
    lock = speed < 40.0f;
    if (eng_fwd(c)) {
        float w1, w2;
        if (!tire_on_ground(&c->tire[0]) && !tire_on_ground(&c->tire[1])) lock = 1;
        w1 = susp_wheel_av(c, 0); w2 = susp_wheel_av(c, 1);
        if (lock) w2 = w1 = (w1 + w2) * 0.5f;
        c->tire[0].av = w1 + diff; c->tire[1].av = w2 + diff;
    }
}
static void eng_limit_free_wheels(MsimCar *c, float w) {
    int i;
    for (i = 0; i < 4; ++i) {
        if (!tire_on_ground(&c->tire[i])) {
            float ww;
            if (i < 2) { if (!eng_fwd(c)) continue; }
            else if (!eng_rwd(c)) continue;
            ww = susp_wheel_av(c, i);
            if (ww * w < 0.0f) ww = 0.0f;
            else if (ww > 0.0f) ww = fminf_(ww, w);
            else if (ww < 0.0f) ww = fmaxf_(ww, w);
            c->tire[i].av = ww;
        }
    }
}
static float eng_smooth_rpm(int shifting, int gear, float dT, float old_rpm, float new_rpm, float inertia) {
    static const float SmoothRPMDecel[2] = {2.5f, 15.0f};
    int fast = (shifting && gear > G_FIRST) || gear == G_NEUTRAL;
    float max_decel = -SmoothRPMDecel[fast ? 1 : 0] * 1000.0f / inertia;
    float rpm = new_rpm;
    if (dT > 0.0f && (rpm - old_rpm) / dT < max_decel) {
        float n = max_decel * dT + old_rpm;
        if (n < rpm) n = rpm;
        rpm = n;
    }
    return rpm * 0.55f + old_rpm * 0.45f;
}
static void eng_do_ecu(MsimCar *c) {
    float limiter;
    if (c->gear <= G_NEUTRAL) return;
    limiter = MPH2MPS(at(c->s.engine.speed_limiter, c->s.engine.n_speed_limiter, 0));
    if (limiter > 0.0f) {
        float cutoff = MPH2MPS(at(c->s.engine.speed_limiter, c->s.engine.n_speed_limiter, 1));
        if (cutoff > 0.0f) {
            float sp = eng_speedometer(c);
            if (sp > limiter) c->throttle *= (1.0f - Clamp((sp - limiter) / cutoff, 0.0f, 1.0f));
        }
    }
}
static float eng_do_nos(MsimCar *c, float dT, int engaged) {
    const MsimNosSpec *n = &c->s.nos;
    float mph, rate = 0.0f, disch, scale = 1.0f;
    if (!eng_has_nos(c)) return 1.0f;
    mph = MPS2MPH(c->abs_speed);
    /* IPlayer::CanRechargeNOS assumed true (no game-mode restriction) */
    if (mph >= n->recharge_min_speed && c->gear >= G_FIRST) {
        float t = Ramp(mph, n->recharge_min_speed, n->recharge_max_speed);
        rate = Lerp(n->recharge_min, n->recharge_max, t);
    }
    if (c->gear < G_FIRST || c->throttle <= 0.0f) engaged = 0;
    if ((mph < 10.0f && !(c->nos_engaged >= 1.0f)) || (mph < 10.0f * 0.5f && c->nos_engaged >= 1.0f)) engaged = 0;
    disch = info_nos_capacity(n);
    if (disch > 0.0f) {
        if (engaged && c->nos_capacity > 0.0f) {
            float d = dT / disch;
            if (c->has_cheater) d *= Lerp(1.0f, 0.5f, c->catchup_cheat);
            c->nos_capacity -= d;
            scale = info_nos_boost(n);
            c->nos_engaged = 1.0f;
            c->nos_capacity = fmaxf_(c->nos_capacity, 0.0f);
        } else if (c->nos_engaged > 0.0f && n->nos_disengage > 0.0f) {
            c->nos_engaged -= dT / n->nos_disengage;
            c->nos_engaged = fmaxf_(c->nos_engaged, 0.0f);
        } else if (c->nos_capacity < 1.0f && rate > 0.0f) {
            float r = dT / rate;
            if (c->has_cheater) r *= Lerp(1.0f, 2.0f, c->catchup_cheat);
            c->nos_capacity += r;
            c->nos_capacity = fminf_(c->nos_capacity, 1.0f);
            c->nos_engaged = 0.0f;
        } else {
            c->nos_engaged = 0.0f;
        }
    } else {
        c->nos_capacity = 0.0f;
        c->nos_engaged = 0.0f;
    }
    return scale;
}
static void eng_do_induction(MsimCar *c, float dT) {
    const MsimInductionSpec *ind = &c->s.induction;
    int type = info_induction_type(ind);
    float desired, rpm, target;
    if (type == 0) { c->spool = 0.0f; c->induction_boost = 0.0f; c->psi = 0.0f; return; }
    desired = Ramp(c->throttle, 0.0f, 0.5f);
    rpm = RPS2RPM(c->eng_av);
    if (eng_gear_changing(c)) desired = 0.0f;
    if (type == 1 && rpm < info_induction_rpm(&c->s.engine, ind)) desired = 0.0f;
    if (c->spool > desired) {
        float st = ind->spool_time_down;
        if (st > EPS) { c->spool = (float)((double)c->spool - (double)dT / st); c->spool = fmaxf_(c->spool, desired); }
        else c->spool = desired;
    } else if (c->spool < desired) {
        float st = ind->spool_time_up;
        if (st > EPS) { c->spool = (float)((double)dT / st + c->spool); c->spool = fminf_(c->spool, desired); }
        else c->spool = desired;
    }
    c->spool = Clamp(c->spool, 0.0f, 1.0f);
    c->induction_boost = msim_induction_boost(&c->s.engine, ind, rpm, c->spool, &target);
    if (c->psi > target) c->psi = fmaxf_(c->psi - dT * 20.0f, target);
    else if (c->psi < target) c->psi = fminf_(c->psi + dT * 20.0f, target);
}
/* InputPlayer::IsAutomaticShift (AI: always automatic) */
static int eng_is_automatic(const MsimCar *c) {
    if (!c->is_player) return 1;
    if (!c->in_automatic) return 0;
    if (c->drag_style) return 0;
    return 1;
}
static void eng_do_shifting(MsimCar *c, float dT) {
    if (eng_is_automatic(c)) eng_auto_shift(c);
    if (c->shift_timer > 0.0f) {
        c->shift_timer -= dT;
        if (c->shift_timer <= 0.0f) c->shift_timer = 0.0f;
    }
    if (c->sport_shifting > 0.0f && c->shift_potential) {
        c->sport_shifting = fmaxf_(c->sport_shifting - dT * (2.0f - c->ctl_gas), 0.0f);
    }
}
static const Pt ClutchPlay[5] = {{-10.0f, 1.0f}, {-7.5f, 0.96f}, {-3.5f, 0.925f}, {-0.3f, 0.875f}, {-0.05f, 0.0f}};
static void eng_simulate(MsimCar *c, float dT) {
    const MsimEngineSpec *e = &c->s.engine;
    const MsimTransSpec *tr = &c->s.transmission;
    int carbon = c->s.game == 1;
    float max_w, min_w, inertia, axle_w, diff_w, wheel_ratio, clutch_ratio, dir, tgr, rpm, et, old, tacc, total, drive, road;
    double bt;
    c->throttle = c->ctl_gas;          /* DoThrottle (engine never blown) */
    c->nos_boost = eng_do_nos(c, dT, c->ctl_nos);
    eng_do_ecu(c);
    eng_do_induction(c, dT);
    eng_do_shifting(c, dT);
    /* UseRevLimiter(): MW 0x6a05e0 is always true; NFSC 6f1230 is input->IsAutomaticShift(), so a manual
     * Carbon gearbox runs up to MAX_RPM instead of RED_LINE */
    max_w = RPM2RPS(carbon && !eng_is_automatic(c) ? e->max_rpm : e->red_line);
    min_w = RPM2RPS(e->idle);
    inertia = info_engine_inertia(e, c->gear != G_NEUTRAL);
    axle_w = eng_diff_av(c, 0);
    diff_w = eng_diff_av(c, 1);
    wheel_ratio = fmaxf_(0.25f, c->num_on_ground * 0.25f);
    clutch_ratio = clutch_update(c, dT);
    dir = c->gear == G_REVERSE ? -1.0f : 1.0f;
    tgr = GEAR_RATIO(c, c->gear) * tr->final_gear * dir;
    rpm = RPS2RPM(c->eng_av);
    if (tr->torque_converter > 0.0f) {
        /* MW 0x6af91e: product order and register use of the exe */
        float cr = (float)(((1.0 - (double)Ramp(rpm, e->idle, c->peak_torque_rpm)) * tr->torque_converter) * c->throttle);
        double k = cr;
        if (eng_gear_changing(c)) k = (double)cr * clutch_ratio;
        tgr = (float)((k + 1.0) * tgr);
    }
    if (tgr == 0.0f && c->gear != G_NEUTRAL) return;
    if (c->gear == G_REVERSE || c->gear == G_FIRST) {
        float idle = 800.0f, idle_w;
        if (c->gear == G_REVERSE) idle *= 3.0f;
        idle_w = RPM2RPS(idle) + min_w;
        if (c->eng_av > idle_w || c->trans_v > idle_w || c->throttle >= 0.1f) clutch_engage(c, 0.05f);
        else clutch_disengage(c);
    } else if (c->gear == G_NEUTRAL) {
        clutch_disengage(c);
    } else {
        clutch_engage(c, 0.25f);
    }
    et = eng_torque_nm(c, rpm);
    if (carbon && c->gear == G_REVERSE) et *= 1.1f;            /* NFSC 0x6ffe60 */
    bt = eng_braking_torque(c, et, rpm);
    /* perfect launch: drag only, not modelled (GetPerfectLaunch() == 0) */
    if (!carbon && !c->staging) bt = (float)bt;   /* MW 0x6afa6f: off the line the stored (float) value is reloaded */
    old = c->trans_v;
    c->trans_v = (float)(((((double)max_w - min_w) / max_w) * tgr) * diff_w + min_w);   /* MW 0x6afa82 order, x87 */
    tacc = (c->trans_v - old) / dT;
    if (c->gear != G_NEUTRAL && c->clutch_state == CL_ENGAGED && bt * axle_w * dir > 0.0f) bt = -bt;
    if (!carbon) total = (float)((double)et * c->throttle + (1.0 - (double)c->throttle) * bt);   /* MW 0x6afadd */
    else { total = et * c->throttle; if (c->throttle < 1e-6f) total += bt; }
    drive = 0.0f; road = 0.0f;
    c->engine_braking = total < 0.0f;
    if (c->gear != G_NEUTRAL) {
        switch (c->clutch_state) {
        case CL_ENGAGED:
            c->clutch_rpm_diff = 0.0f;
            drive = total;
            road -= total * wheel_ratio;
            break;
        case CL_ENGAGING: {   /* x87 rounding as MW 0x6afb58: diff, rpm delta and clutch torque stay in registers */
            double diff = (double)c->eng_av - (double)c->trans_v, stiff = 20.0, rd, ct;
            if (diff > 300.0) diff = 300.0; else if (diff < -300.0) diff = -300.0;
            rd = ((double)c->trans_v - (double)c->eng_av) * (double)RPS2RPM(1.0f);
            if (c->clutch_rpm_diff != 0.0f && rd * c->clutch_rpm_diff < 0.0 && fabs(rd) > 2000.0 && Abs(c->clutch_rpm_diff) > 2000.0f) stiff *= 0.5;
            c->clutch_rpm_diff = (float)rd;
            ct = (diff * stiff) * (double)clutch_ratio;
            drive = (float)((double)drive + ct);
            road = (float)((double)road - ct * (double)wheel_ratio);
            break;
        }
        case CL_DISENGAGED: c->clutch_rpm_diff = 0.0f; break;
        default: break;
        }
    }
    if (c->gear != G_NEUTRAL && c->clutch_state == CL_ENGAGED) {
        /* x87 rounding as MW 0x6afc47: 1/inertia multiply, response sum kept in a register */
        double inv = 1.0 / (double)inertia, rs;
        float d = (float)(((double)road + (double)total) * inv - (double)tacc), resp = (float)inv, r1;
        float split = 1.0f - tr->torque_split;
        if (eng_fwd(c)) { float g = Abs(tgr); resp = (float)(((double)(1.0f - split) * g * g) * (double)0.05f + (double)resp); }
        rs = resp;
        if (eng_rwd(c)) { float g = Abs(tgr); rs = ((double)g * g * split) * (double)0.05f + (double)resp; }
        r1 = (float)((double)d / rs);
        drive += fminf_(r1, 0.0f);
        road -= r1 * wheel_ratio;
    }
    if (c->gear != G_NEUTRAL) {
        if (c->clutch_state == CL_ENGAGED && c->num_on_ground > 0) {
            float slip = eng_drive_wheel_slippage(c), delta = c->trans_v - c->eng_av;
            if (c->throttle > 0.2f && slip * dir > 0.1f && c->gear <= G_FIRST && delta < 0.0f) {
                c->trans_v = c->eng_av;
                eng_set_diff_av(c, c->eng_av / tgr);
            } else {
                float mt = Abs(total);
                road += Clamp(delta * 20.0f, -mt, mt);
            }
        }
        if (c->gear == G_FIRST || c->gear == G_REVERSE) {
            float td = total + road;
            if (road < total && td < 0.0f) {
                float k = tgraph_value(ClutchPlay, 5, td * 1000.0f);
                road = (float)(((double)k * tr->clutch_slip) * (double)td + (double)road);   /* MW 0x6afe32 order */
            }
        }
    }
    if (c->gear != G_NEUTRAL && c->throttle > 0.0f && c->gear <= G_FIRST && c->clutch_state == CL_ENGAGED && road * total < 0.0f) {
        /* MW 0x6aff01: pr, slip and allowed stay in registers */
        double pr = 1.0 - (double)Ramp(rpm, e->idle, c->peak_torque_rpm) * c->throttle;
        double allowed = 1.0 - ((double)tr->clutch_slip * c->throttle) * pr;
        road = (float)((allowed * allowed) * (double)road);
    }
    {   /* MW 0x6aff3a: the acceleration is stored, the unrounded value integrates */
        double aa = ((double)road + (double)total) / (double)inertia;
        c->eng_aa = (float)aa;
        c->eng_av = (float)(aa * (double)dT + (double)c->eng_av);
    }
    c->eng_av = Clamp(c->eng_av, min_w, max_w);
    if (tgr != 0.0f) eng_limit_free_wheels(c, max_w / tgr);
    if (c->trans_v > max_w && tgr != 0.0f) {
        if (drive * tgr > 0.0f) drive = 0.0f;
        c->trans_v = max_w;
        eng_set_diff_av(c, max_w / tgr);
    }
    if (drive > 0.0f && c->has_cheater) drive *= c->catchup_cheat * (carbon ? 0.75f : 0.5f) + 1.0f;
    c->drive_torque_out = drive * tgr * GEAR_EFF(c, c->gear);
    c->rpm = eng_smooth_rpm(eng_gear_changing(c) || c->clutch_state == CL_DISENGAGED, c->gear, dT, c->rpm, RPS2RPM(c->eng_av), inertia);
    if (c->clutch_state || c->staging) c->shift_potential = SP_NONE;
    else c->shift_potential = eng_find_shift_potential(c, c->gear, RPS2RPM(c->trans_v));
}
static void eng_match_speed(MsimCar *c, float speed) {
    eng_reset(c);
    c->eng_aa = 0.0f; c->sport_shifting = 0.0f; c->shift_timer = 0.0f;
    c->gear = eng_guess_gear(c, speed);
    c->rpm = eng_guess_rpm(c, speed, c->gear);
    c->eng_av = RPM2RPS(c->rpm);
    c->trans_v = c->eng_av;
    clutch_engage(c, 0.0f);
}

/* ================================================================ InputPlayer */
static void input_player(MsimCar *c) {
    float gas = c->in_gas, brake = c->in_brake;
    int dir = c->in_shift_req;
    c->in_shift_req = 0;
    c->ctl_nos = c->in_nos;
    c->ctl_ebrake = c->in_ebrake > 0.0f ? c->in_ebrake : 0.0f;
    if (!c->is_player) {       /* AI / scripted: controls written directly, automatic gearbox */
        c->ctl_gas = gas; c->ctl_brake = brake; c->ctl_steer = c->in_steer;
        return;
    }
    if (gas > 1.0f - 0.05f) gas = 1.0f;     /* VehicleSystem::PAD_DEAD_ZONE (SPEED.EXE flt_8F876C) */
    if (gas < 0.05f) gas = 0.0f;
    if (brake > 1.0f - 0.05f) brake = 1.0f;
    if (brake < 0.05f) brake = 0.0f;
    c->ctl_gas = gas; c->ctl_brake = brake;
    if (dir) {   /* InputPlayer::DoShifting */
        int top = eng_top_gear(c), cur = c->gear, desired = cur + dir;
        if (desired < 1) desired = 1;
        if (desired > top) desired = top;
        if (cur != 0 && desired != cur && !(c->staging && desired > 2)) {
            if (!eng_is_automatic(c)) eng_do_gear_change(c, desired);
            else eng_sport_shift(c, desired);
        }
    }
    {   /* DoAutoReverse */
        float speed = c->speed;
        if (c->gear != G_REVERSE) {
            if (speed < 2.5f && brake > 0.0f && gas == 0.0f) eng_do_gear_change(c, G_REVERSE);
        } else if (speed > -5.0f && (brake == 0.0f || gas > 0.0f)) {
            eng_do_gear_change(c, G_FIRST);
        }
        if (c->gear == G_REVERSE) { c->ctl_gas = brake; c->ctl_brake = gas; }
    }
    if (!(gas > 0.0f) && !(brake > 0.0f)) {   /* DoAutoBraking */
        float speed = c->speed;
        if (c->gear > G_REVERSE) {
            if (speed < 8.0f) c->ctl_brake = 1.0f - Ramp(speed, 0.0f, 8.0f) * 0.75f;
        } else {
            c->ctl_brake = 1.0f - Ramp(-speed, 0.0f, 10.0f) * 0.75f;
        }
    }
    if (c->ctl_ebrake != 0.0f) c->ctl_brake = 0.0f;
    c->ctl_steer = c->in_steer;
}

/* ================================================================ API */
static void car_place(MsimCar *c, const float pos[3], const float q[4]) {   /* RigidBody::PlaceObject */
    c->state = 0;
    rb_set_orientation_q(c, q);
    vset(c->force, 0, 0, 0); vset(c->torque, 0, 0, 0);
    vset(c->lin_vel, 0, 0, 0); vset(c->ang_vel, 0, 0, 0);
    vcpy(c->pos, pos);
    c->levers_in_contact = 0;
    rb_update_collider(c);
}
static void susp_reset(MsimCar *c) {                  /* SuspensionRacer::Reset */
    v3 up; int i; unsigned n = 0;
    vcpy(up, c->mat[1]);
    c->game_breaker = 0.0f;
    for (i = 0; i < 4; ++i) {
        MsimTire *w = &c->tire[i];
        float m[4][4]; v3 zero = {0, 0, 0};
        wheel_reset(w);
        memcpy(m, c->mat, sizeof(m));
        m[3][0] = c->pos[0]; m[3][1] = c->pos[1]; m[3][2] = c->pos[2]; m[3][3] = 1.0f;
        if (wheel_update_position(c, w, c->ang_vel, c->lin_vel, m, zero, 0.0f, w->radius, c->dim[1] * 2.0f)) {  /* InitPosition */
            v3 gn; float upness, nc;
            vset(gn, w->normal[0], w->normal[1], w->normal[2]);
            upness = Clamp(vdot(gn, up), 0.0f, 1.0f);
            nc = w->normal[3] + chassis_ride_height(c, i) * upness;
            if (nc < 0.0f) nc = 0.0f;
            w->compression = nc;
            if (nc > 0.0f) n++;
        }
    }
    c->num_on_ground = (int)n;
    steering_reset(c);
    burnout_reset(c);
    drift_reset(c);
}

void msim_init(MsimCar *c, const MsimSpecs *specs, MsimGroundFn ground, void *user) {
    const MsimBodySpec *b;
    const MsimChassisSpec *ch;
    float w2, h2, l2; int i;
    static const float origin[3] = {0, 0, 0}, ident[4] = {0, 0, 0, 1};
    memset(c, 0, sizeof(*c));
    c->s = *specs;
    b = &c->s.body; ch = &c->s.chassis;
    c->ground = ground; c->ground_user = user;
    c->handling_setting = 1;
    c->player_steering = 1; c->is_player = 1; c->in_automatic = 1;
    /* RigidBody ctor: dimension, Util_GenerateCarTensor (Box(mass, 2w, 2h, 2l) * TENSOR_SCALE) */
    for (i = 0; i < 3; ++i) c->dim[i] = fmaxf_(0.001f, b->dimension[i]);
    c->mass = b->mass;
    c->oom = 1.0f / b->mass;
    w2 = Sq(2.0f * b->dimension[0]); h2 = Sq(2.0f * b->dimension[1]); l2 = Sq(2.0f * b->dimension[2]);
    c->inertia[0] = (h2 + l2) / 12.0f * b->mass * b->tensor_scale[0];
    c->inertia[1] = (w2 + l2) / 12.0f * b->mass * b->tensor_scale[1];
    c->inertia[2] = (w2 + h2) / 12.0f * b->mass * b->tensor_scale[2];
    c->radius = vlen(b->dimension);
    vcpy(c->cog, b->cg);
    if (vlensq(b->drag) > 0.0f) c->status |= RB_STATUS_DRAG;
    if (vlensq(b->drag_angular) > 0.0f) c->status |= RB_STATUS_ANGDRAG;
    /* SuspensionRacer::CreateTires */
    for (i = 0; i < 4; ++i) {
        int a = i >> 1;
        MsimTire *t = &c->tire[i];
        tire_ctor(t, msim_wheel_diameter(&c->s.tires, i < 2) * 0.5f, i);
        t->local_arm[0] = (i & 1 ? 1.0f : -1.0f) * (ch->track_width[a] - c->s.tires.section_width[a] * 0.001f) * 0.5f;
        t->local_arm[1] = -c->dim[1];
        t->local_arm[2] = a == 0 ? ch->front_axle : ch->front_axle - ch->wheel_base;
    }
    avgw_init(&c->steer.input_average, 0.55f, 60.0f);
    avgw_init(&c->steer.input_speed_coeff_average, 0.15f, 60.0f);
    /* EngineRacer ctor */
    c->gear = G_NEUTRAL; c->nos_capacity = 1.0f; c->nos_boost = 1.0f;
    eng_reset(c);
    c->nos_capacity = c->s.nos.nos_capacity > 0.0f ? 1.0f : 0.0f;
    eng_calc_shift_points(c);
    car_place(c, origin, ident);
    susp_reset(c);
}
void msim_reset(MsimCar *c, const float pos[3], const float orient[4]) {
    car_place(c, pos, orient);
    c->jump_time = 0.0f; c->jump_altitude = 0.0f;
    c->drive_torque_out = 0.0f;
    eng_reset(c);
    susp_reset(c);
    c->in_shift_req = 0;
}
void msim_set_input(MsimCar *c, float gas, float brake, float ebrake, float steer, int nos, int shift_up, int shift_down, int automatic) {
    c->in_gas = gas; c->in_brake = brake; c->in_ebrake = ebrake; c->in_steer = steer;
    c->in_nos = nos; c->in_automatic = automatic;
    c->in_shift_req = (shift_up ? 1 : 0) - (shift_down ? 1 : 0);
}
void msim_step(MsimCar *c, float dt) {
    c->sim_time += dt;                 /* Sim::GetTime() for this tick (see CARS_PLAN note) */
    rb_begin_frame(c, dt);
    rb_end_frame(c);
    {   /* PVehicle: signed speed along the body forward, absolute = |v| */
        float a = vlen(c->lin_vel);
        c->abs_speed = a;
        c->speed = vdot(c->lin_vel, c->mat[2]) < 0.0f ? -a : a;
    }
    input_player(c);
    eng_simulate(c, dt);
    susp_simulate(c, dt);
    c->had_collision = 0;
}
void msim_set_position(MsimCar *c, const float pos[3]) { vcpy(c->pos, pos); }
void msim_set_orientation(MsimCar *c, const float q[4]) { rb_set_orientation_q(c, q); }
void msim_set_velocity(MsimCar *c, const float lin[3], const float ang[3]) {
    if (lin) vcpy(c->lin_vel, lin);
    if (ang) vcpy(c->ang_vel, ang);
    if (c->state == 1) c->state = 0;
}
void msim_apply_impulse(MsimCar *c, const float impulse[3], const float p[3]) {
    /* host collision response helper (not an MW function): dv = J/m, dw = InvWorldTensor (r x J) */
    v3 cg, r, t;
    vscaleadd(c->lin_vel, impulse, c->oom, c->lin_vel);
    vrot(cg, c->cog, c->mat); vadd(cg, cg, c->pos);
    vsub(r, p, cg);
    vcross(t, r, impulse);
    vrot(t, t, c->inv_world_tensor);
    vadd(c->ang_vel, c->ang_vel, t);
    c->state = 0;
    c->had_collision = 1;
}
void msim_on_collision(MsimCar *c, int type, float impulse, const float normal[3], const float position[3], const float closing_vel[3],
                       const float body_vel[3]) {
    if (type == 0 || type == 1) {
        c->had_collision = 1;
        if (impulse > 10.0f) {
            float damper = Ramp(impulse, 10.0f, 40.0f);
            c->steer.collision_timer = fmaxf_(damper, c->steer.collision_timer);
        }
    }
    if (type == 2) c->last_ground_collision = c->sim_time;
    if (type == 1 && normal && position && closing_vel && body_vel) {
        if (Abs(normal[1]) < 0.1f && vlensq(closing_vel) < 56.25f) {
            const float *fwd = c->mat[2], *right = c->mat[0];
            if (c->steer.wall_nose_turn == 0.0f && vlensq(body_vel) < 6.25f && vdot(normal, fwd) <= 0.0f) {
                v3 rp; vsub(rp, position, c->pos);
                if (vdot(rp, fwd) > c->dim[2] * 0.75f) {
                    float d = vdot(normal, right);
                    c->steer.wall_nose_turn = (d > 0.0f ? 1.0f : -1.0f) - d;
                }
            }
            if (c->steer.wall_side_turn == 0.0f && c->speed < 0.0f) {
                float dd = vdot(normal, right);
                if (Abs(dd) > EPS) {
                    v3 rp; vsub(rp, position, c->pos);
                    if (Abs(vdot(rp, fwd)) > c->dim[2] * 0.75f) c->steer.wall_side_turn = dd;
                }
            }
        }
    }
}
void msim_match_speed(MsimCar *c, float speed) {
    int i;
    eng_match_speed(c, speed);
    for (i = 0; i < 4; ++i) tire_match_speed(&c->tire[i], speed);
    burnout_reset(c);
    drift_reset(c);
}

static int flat_ground(void *user, const float pos[3], float *h, float n[3], MsimSurface *s) {
    (void)user; (void)pos;
    *h = 0.0f; n[0] = 0.0f; n[1] = 1.0f; n[2] = 0.0f;
    s->key = 0x19db2f1eu; s->rolling_resistance = 1.0f; s->drive_grip = 1.0f; s->lateral_grip = 1.0f; s->stick = 0.0f;  /* asphalt */
    return 1;
}
void msim_rest_pose(const MsimSpecs *specs, float *origin_height, float *pitch, float compression[4]) {
    static MsimCar car;   /* static scratch: not re-entrant, not used by msim_step */
    float pos[3], q[4] = {0, 0, 0, 1}; int i;
    msim_init(&car, specs, flat_ground, 0);
    car.is_player = 0; car.player_steering = 0;
    pos[0] = 0.0f; pos[2] = 0.0f;
    pos[1] = car.dim[1] + fmaxf_(INCH2METERS(specs->chassis.ride_height[0]), INCH2METERS(specs->chassis.ride_height[1])) * 0.5f;
    msim_reset(&car, pos, q);
    msim_set_input(&car, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, 0, 1);
    for (i = 0; i < 600; ++i) msim_step(&car, MSIM_DT);
    if (origin_height) *origin_height = car.pos[1];
    if (pitch) *pitch = asinf(Clamp(car.mat[2][1], -1.0f, 1.0f));
    if (compression) for (i = 0; i < 4; ++i) compression[i] = car.tire[i].compression;
}

/* ================================================================ getters */
float msim_GetCompression(const MsimCar *c, int i) { return c->tire[i].compression; }
float msim_GetRideHeight(const MsimCar *c, int i) { return chassis_ride_height(c, i); }
float msim_GetWheelRadius(const MsimCar *c, int i) { return c->tire[i].radius; }
float msim_GetWheelAngularVelocity(const MsimCar *c, int i) { return susp_wheel_av(c, i); }
float msim_GetWheelSlip(const MsimCar *c, int i) { return c->tire[i].slip; }
float msim_GetWheelSkid(const MsimCar *c, int i) { return c->tire[i].lateral_speed; }
float msim_GetToleratedSlip(const MsimCar *c, int i) { return c->tire[i].max_slip; }
int msim_IsWheelOnGround(const MsimCar *c, int i) { return tire_on_ground(&c->tire[i]); }
float msim_GetWheelSteer(const MsimCar *c, int i) { return i < 2 ? RAD2ANGLE(c->steer.wheels[i]) : 0.0f; }
void msim_GetWheelLocalPos(const MsimCar *c, int i, float out[3]) { vcpy(out, c->tire[i].local_arm); }
void msim_GetWheelPos(const MsimCar *c, int i, float out[3]) { vcpy(out, c->tire[i].position); }
void msim_GetWheelVelocity(const MsimCar *c, int i, float out[3]) { vcpy(out, c->tire[i].velocity); }
float msim_GetWheelLoad(const MsimCar *c, int i) { return c->tire[i].load; }
float msim_GetWheelSlipAngle(const MsimCar *c, int i) { return c->tire[i].slip_angle; }
int msim_GetNumWheelsOnGround(const MsimCar *c) { return c->num_on_ground; }
float msim_GetRenderMotion(const MsimCar *c) { return c->s.chassis.render_motion; }
float msim_GetRPM(const MsimCar *c) { return c->rpm; }
float msim_GetMinRPM(const MsimCar *c) { return c->s.engine.idle; }
float msim_GetMaxRPM(const MsimCar *c) { return c->s.engine.max_rpm; }
float msim_GetRedline(const MsimCar *c) { return c->s.engine.red_line; }
float msim_GetHorsePower(const MsimCar *c) { return NM2HP(eng_torque_nm(c, c->rpm) * c->throttle, c->rpm); }
float msim_GetMinHorsePower(const MsimCar *c) {
    return FTLB2HP(msim_engine_torque_ftlb(&c->s.engine, c->s.engine.idle) * c->s.engine.idle, 1.0f);
}
float msim_GetMaxHorsePower(const MsimCar *c) { return c->max_hp; }
int msim_GetGear(const MsimCar *c) { return c->gear; }
int msim_GetTopGear(const MsimCar *c) { return eng_top_gear(c); }
int msim_IsGearChanging(const MsimCar *c) { return eng_gear_changing(c); }
int msim_GetGearChangeCount(const MsimCar *c) { return c->gear_changes; }
int msim_GetLastShiftDir(const MsimCar *c) { return c->last_shift_dir; }
float msim_GetSpeedometer(const MsimCar *c) { return eng_speedometer(c); }
float msim_GetMaxSpeedometer(const MsimCar *c) { return engine_max_speedometer(c); }
float msim_GetSpeed(const MsimCar *c) { return c->speed; }
float msim_GetInductionPSI(const MsimCar *c) { return c->psi; }
float msim_GetInductionSpool(const MsimCar *c) { return c->spool; }
float msim_GetNOSCapacity(const MsimCar *c) { return c->nos_capacity; }
float msim_GetNOSBoost(const MsimCar *c) { return c->nos_boost; }
int msim_IsNOSEngaged(const MsimCar *c) { return c->nos_engaged >= 1.0f; }
int msim_HasNOS(const MsimCar *c) { return eng_has_nos(c); }
int msim_IsStaging(const MsimCar *c) { return c->staging; }
float msim_GetShiftPoint(const MsimCar *c, int from_gear, int to_gear) { return eng_shift_point(c, from_gear, to_gear); }
void msim_GetPose(const MsimCar *c, float pos[3], float q[4], float mat[4][4]) {
    if (pos) vcpy(pos, c->pos);
    if (q) memcpy(q, c->orient, sizeof(c->orient));
    if (mat) {
        memcpy(mat, c->mat, sizeof(c->mat));
        mat[3][0] = c->pos[0]; mat[3][1] = c->pos[1]; mat[3][2] = c->pos[2]; mat[3][3] = 1.0f;
    }
}

/* ================================================================ tables + upgrades */
const MsimCarDef msim_mw_cars[] = {
#include "msim_mw_table.inc"
};
const int msim_mw_num_cars = (int)(sizeof(msim_mw_cars) / sizeof(msim_mw_cars[0]));
const MsimSurfaceDef msim_mw_surfaces[] = {
#include "msim_mw_table_surfaces.inc"
};
const int msim_mw_num_surfaces = (int)(sizeof(msim_mw_surfaces) / sizeof(msim_mw_surfaces[0]));
const MsimCarDef msim_carbon_cars[] = {
#include "msim_carbon_table.inc"
};
const int msim_carbon_num_cars = (int)(sizeof(msim_carbon_cars) / sizeof(msim_carbon_cars[0]));
const MsimSurfaceDef msim_carbon_surfaces[] = {
#include "msim_carbon_table_surfaces.inc"
};
const int msim_carbon_num_surfaces = (int)(sizeof(msim_carbon_surfaces) / sizeof(msim_carbon_surfaces[0]));

static int name_eq(const char *a, const char *b) {
    while (*a && *b) { if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0; ++a; ++b; }
    return *a == *b;
}
const MsimCarDef *msim_find_car(const char *name) {
    int i;
    for (i = 0; i < msim_mw_num_cars; ++i) if (name_eq(msim_mw_cars[i].name, name)) return &msim_mw_cars[i];
    for (i = 0; i < msim_carbon_num_cars; ++i) if (name_eq(msim_carbon_cars[i].name, name)) return &msim_carbon_cars[i];
    return 0;
}
const MsimSurfaceDef *msim_find_surface(const char *name) {
    int i;
    for (i = 0; i < msim_mw_num_surfaces; ++i) if (name_eq(msim_mw_surfaces[i].name, name)) return &msim_mw_surfaces[i];
    return 0;
}
const MsimSurfaceDef *msim_find_surface_game(const char *name, int game) {
    int i;
    if (game == 1)
        for (i = 0; i < msim_carbon_num_surfaces; ++i)
            if (name_eq(msim_carbon_surfaces[i].name, name)) return &msim_carbon_surfaces[i];
    return msim_find_surface(name);
}
/* PUPartNode blend (SPEED.EXE 0x677ce0, BlendParts_float_ 0x676280): every float = a*(1-t) + b*t,
 * element-wise; array length = max(len(lo), len(hi)), a missing element reads as 0.
 * Int words here are only the Num_ counts -> max. */
static void lerp_part(void *out, const void *lo, const void *hi, size_t size, const size_t *int_offs, int n_int, float t) {
    size_t w, nw = size / 4; int k;
    unsigned char *o = (unsigned char *)out;
    const unsigned char *a = (const unsigned char *)lo, *b = (const unsigned char *)hi;
    for (w = 0; w < nw; ++w) {
        int is_int = 0;
        for (k = 0; k < n_int; ++k) if (int_offs[k] == w * 4) is_int = 1;
        if (is_int) {
            int ia, ib, r; memcpy(&ia, a + w * 4, 4); memcpy(&ib, b + w * 4, 4);
            r = ia > ib ? ia : ib; memcpy(o + w * 4, &r, 4);
        } else {
            float fa, fb, r; memcpy(&fa, a + w * 4, 4); memcpy(&fb, b + w * 4, 4);
            r = fa * (1.0f - t) + fb * t; memcpy(o + w * 4, &r, 4);
        }
    }
}
#define PART(field, type, ioffs, nio, idx) do { \
        int L = levels ? levels[idx] : 0, M = def->max_level[idx]; \
        if (L <= 0 || M <= 0) out->field = def->field[0]; \
        else if (L >= M) out->field = def->field[2];   /* t >= 1: ChangeWithDefault(hi) */ \
        else { float t = (float)L / (float)M; \
               lerp_part(&out->field, &def->field[1], &def->field[2], sizeof(type), ioffs, nio, t); } \
    } while (0)
void msim_specs_build(const MsimCarDef *def, const int *levels, MsimSpecs *out) {
    static const size_t tire_i[2] = {offsetof(MsimTireSpec, n_yaw_control), offsetof(MsimTireSpec, n_drift_yaw_control)};
    static const size_t trans_i[3] = {offsetof(MsimTransSpec, n_gear_ratio), offsetof(MsimTransSpec, n_differential),
                                      offsetof(MsimTransSpec, n_gear_efficiency)};
    static const size_t eng_i[3] = {offsetof(MsimEngineSpec, n_torque), offsetof(MsimEngineSpec, n_speed_limiter),
                                    offsetof(MsimEngineSpec, n_engine_braking)};
    memset(out, 0, sizeof(*out));
    out->body = def->body;
    PART(tires, MsimTireSpec, tire_i, 2, MSIM_UP_TIRES);
    PART(brakes, MsimBrakeSpec, 0, 0, MSIM_UP_BRAKES);
    PART(chassis, MsimChassisSpec, 0, 0, MSIM_UP_CHASSIS);
    PART(transmission, MsimTransSpec, trans_i, 3, MSIM_UP_TRANSMISSION);
    PART(engine, MsimEngineSpec, eng_i, 3, MSIM_UP_ENGINE);
    PART(induction, MsimInductionSpec, 0, 0, MSIM_UP_INDUCTION);
    PART(nos, MsimNosSpec, 0, 0, MSIM_UP_NOS);
    out->game = def->game;
}
