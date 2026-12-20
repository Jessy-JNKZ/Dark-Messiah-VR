// OpenXR (XR_KHR_D3D11_enable) : quad (menus) et couche de projection stereo (monde).
#include "xr.h"
#include "stealthring.h"
#include "vitals.h"
#include "theme.h"
#include "log.h"
#include "logo.h"
#include "icons.h"
#include "itemicons.h"
#include "ui.h"
#include "input.h"
#include "bridge.h"
#include "view.h"
#include "rec.h"
#include <vector>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cmath>

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

namespace dmvr {
enum class Phase { Idle, InstanceOk, Disabled, SessionCreated };
static Phase g_phase = Phase::Idle;
static XrInstance g_inst = XR_NULL_HANDLE;
static XrSystemId g_sys = XR_NULL_SYSTEM_ID;
static XrSession g_sess = XR_NULL_HANDLE;
static XrSpace g_space = XR_NULL_HANDLE, g_viewSpace = XR_NULL_HANDLE, g_stage = XR_NULL_HANDLE;
static float g_eyeFloor = 0.f; static bool g_eyeFloorValid = false;   // hauteur des yeux au-dessus du sol (espace STAGE)
static bool g_bodyExt = false;

struct Sc { XrSwapchain h = XR_NULL_HANDLE; std::vector<XrSwapchainImageD3D11KHR> img; UINT w = 0, ht = 0; };
// ---- clips GIF : memoire de la derniere image de chaque swapchain, puis description des couches pour l'enregistreur ----
struct ScTex { XrSwapchain h; ID3D11Texture2D* tex; };
static ScTex g_scTex[32]; static int g_nScTex = 0;
static XrResult AcquireImage(Sc& s, uint32_t* idx) {
  const XrResult r = xrAcquireSwapchainImage(s.h, nullptr, idx);
  if (XR_SUCCEEDED(r) && *idx < s.img.size()) {
    int k = 0; while (k < g_nScTex && g_scTex[k].h != s.h) ++k;
    if (k < 32) { if (k == g_nScTex) ++g_nScTex; g_scTex[k] = { s.h, s.img[*idx].texture }; }
  }
  return r;
}
static ID3D11Texture2D* TexOf(XrSwapchain h) { for (int k = 0; k < g_nScTex; ++k) if (g_scTex[k].h == h) return g_scTex[k].tex; return nullptr; }
static Sc g_scQuad, g_scEye[2], g_scHud;
static bool g_cylOk = false, g_hudCurved = true;
static float g_hudDist = 1.6f, g_hudWidth = 1.8f, g_pointScale = 1.5f;

static float g_headPos[3] = {}, g_headQuat[4] = {0,0,0,1};
static bool g_headValid = false;
static float g_hmdHH = 0.f, g_hmdHV = 0.f;   // demi-angles (rad) du champ de vision du casque
static XrTime g_predTime = 0, g_period = 0;
static bool g_wristInFrame = false, g_wristOff = false;   // securite : la plaque est coupee si le runtime la refuse
static bool g_running = false;
static LUID g_luid{};
static unsigned g_frameNo = 0, g_stereoNo = 0;
// Plan "menu" (pause, chargement) : place une fois devant le joueur, puis fixe dans l'espace.
static bool g_menuPlaced = false;
static float g_menuPos[3] = {0.f, 0.f, -2.f}, g_menuYaw = 0.f, g_menuHead[3] = {};

#define XR_CHECK(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) { LogXr(#call, r_); return false; } } while (0)

static void LogXr(const char* what, XrResult r) {
  char buf[XR_MAX_RESULT_STRING_SIZE] = {};
  if (g_inst) xrResultToString(g_inst, r, buf);
  Log("OpenXR: %s a echoue: %d (%s)", what, (int)r, buf);
}

bool Xr_QueryAdapter(LUID* luid) {
  if (g_phase == Phase::Disabled) return false;
  if (g_phase == Phase::Idle) {
    uint32_t n = 0; xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr);
    std::vector<XrExtensionProperties> ext(n, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, n, &n, ext.data());
    bool hasD3D11 = false;
    for (auto& e : ext) if (!strcmp(e.extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME)) hasD3D11 = true;
    Log("OpenXR: %u extensions runtime, D3D11 enable = %d", n, (int)hasD3D11);
    { bool cyl = false; for (auto& e : ext) if (!strcmp(e.extensionName, "XR_KHR_composition_layer_cylinder")) cyl = true;
      Log("OpenXR: XR_KHR_composition_layer_cylinder (fenetre incurvee) = %s", cyl ? "DISPONIBLE" : "absente"); }
    for (auto& e : ext) Log("OpenXR: extension runtime %s", e.extensionName);   // diag : suivi du corps (XR_FB_body_tracking...) disponible ?
    if (!hasD3D11) { g_phase = Phase::Disabled; return false; }

    std::vector<const char*> exts = { XR_KHR_D3D11_ENABLE_EXTENSION_NAME };
    for (auto& e : ext) if (!strcmp(e.extensionName, XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME)) { exts.push_back(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME); g_cylOk = true; }
    for (auto& e : ext) if (!strcmp(e.extensionName, XR_FB_BODY_TRACKING_EXTENSION_NAME)) { exts.push_back(XR_FB_BODY_TRACKING_EXTENSION_NAME); g_bodyExt = true; }
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy_s(ci.applicationInfo.applicationName, "DarkMessiahVR");
    ci.applicationInfo.applicationVersion = 1;
    strcpy_s(ci.applicationInfo.engineName, "Source");
    ci.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    ci.enabledExtensionCount = (uint32_t)exts.size(); ci.enabledExtensionNames = exts.data();
    XrResult r = xrCreateInstance(&ci, &g_inst);
    if (XR_FAILED(r)) { LogXr("xrCreateInstance", r); g_phase = Phase::Disabled; return false; }
    XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
    xrGetInstanceProperties(g_inst, &ip);
    Log("OpenXR: runtime '%s' v%u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
        XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
    g_phase = Phase::InstanceOk;
  }
  XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO}; si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  XrResult r = xrGetSystem(g_inst, &si, &g_sys);
  if (XR_FAILED(r)) { LogXr("xrGetSystem (casque non pret ?)", r); return false; }
  XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES}; xrGetSystemProperties(g_inst, g_sys, &sp);
  Log("OpenXR: systeme '%s' maxSwapchain=%ux%u", sp.systemName,
      sp.graphicsProperties.maxSwapchainImageWidth, sp.graphicsProperties.maxSwapchainImageHeight);

  PFN_xrGetD3D11GraphicsRequirementsKHR fn = nullptr;
  XR_CHECK(xrGetInstanceProcAddr(g_inst, "xrGetD3D11GraphicsRequirementsKHR", (PFN_xrVoidFunction*)&fn));
  XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
  XR_CHECK(fn(g_inst, g_sys, &req));
  g_luid = req.adapterLuid;
  Log("OpenXR: adapter LUID %08lX:%08lX, feature level min 0x%X", (unsigned long)g_luid.HighPart,
      (unsigned long)g_luid.LowPart, (unsigned)req.minFeatureLevel);
  *luid = g_luid;
  return true;
}


// ---- Entrees : manettes Touch (actions OpenXR) ----
static XrActionSet g_set = XR_NULL_HANDLE;
static XrAction g_aStick, g_aTrig, g_aSqz, g_aPrim, g_aSec, g_aMenu, g_aThumbClk, g_aGrip, g_aAim, g_aHaptic;
// vibration demandee par le thread du jeu, appliquee au prochain PollInput (thread du rendu) : amplitude (0 = rien), duree (ms)
static volatile float g_hapAmp[2] = {}; static volatile LONG g_hapMs[2] = {}, g_hapReq[2] = {};
static XrPath g_hand[2];
static XrSpace g_gripSp[2] = {}, g_aimSp[2] = {};
static bool g_inputOk = false;
static DWORD g_stereoTick = 0;
bool Xr_StereoActive() { return g_stereoTick && GetTickCount() - g_stereoTick < 400; }
static VrInput g_in{};

static XrPath P(const char* s) { XrPath p = 0; xrStringToPath(g_inst, s, &p); return p; }
static XrAction MakeAction(const char* name, XrActionType t, bool bothHands) {
  XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};
  ai.actionType = t; strcpy_s(ai.actionName, name); strcpy_s(ai.localizedActionName, name);
  if (bothHands) { ai.countSubactionPaths = 2; ai.subactionPaths = g_hand; }
  XrAction a = XR_NULL_HANDLE; xrCreateAction(g_set, &ai, &a); return a;
}

static bool InitInput() {
  g_hand[0] = P("/user/hand/left"); g_hand[1] = P("/user/hand/right");
  XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
  strcpy_s(si.actionSetName, "gameplay"); strcpy_s(si.localizedActionSetName, "Gameplay");
  XR_CHECK(xrCreateActionSet(g_inst, &si, &g_set));
  g_aStick = MakeAction("stick", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
  g_aTrig = MakeAction("trigger", XR_ACTION_TYPE_FLOAT_INPUT, true);
  g_aSqz = MakeAction("squeeze", XR_ACTION_TYPE_FLOAT_INPUT, true);
  g_aPrim = MakeAction("primary", XR_ACTION_TYPE_BOOLEAN_INPUT, true);   // X / A
  g_aSec = MakeAction("secondary", XR_ACTION_TYPE_BOOLEAN_INPUT, true);  // Y / B
  g_aMenu = MakeAction("menu", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
  g_aThumbClk = MakeAction("thumbclick", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
  g_aGrip = MakeAction("grip_pose", XR_ACTION_TYPE_POSE_INPUT, true);
  g_aAim = MakeAction("aim_pose", XR_ACTION_TYPE_POSE_INPUT, true);
  g_aHaptic = MakeAction("haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, true);

  struct B { XrAction a; const char* path; };
  B b[] = {
    {g_aStick, "/user/hand/left/input/thumbstick"}, {g_aStick, "/user/hand/right/input/thumbstick"},
    {g_aTrig, "/user/hand/left/input/trigger/value"}, {g_aTrig, "/user/hand/right/input/trigger/value"},
    {g_aSqz, "/user/hand/left/input/squeeze/value"}, {g_aSqz, "/user/hand/right/input/squeeze/value"},
    {g_aPrim, "/user/hand/left/input/x/click"}, {g_aPrim, "/user/hand/right/input/a/click"},
    {g_aSec, "/user/hand/left/input/y/click"}, {g_aSec, "/user/hand/right/input/b/click"},
    {g_aMenu, "/user/hand/left/input/menu/click"},
    {g_aThumbClk, "/user/hand/left/input/thumbstick/click"}, {g_aThumbClk, "/user/hand/right/input/thumbstick/click"},
    {g_aGrip, "/user/hand/left/input/grip/pose"}, {g_aGrip, "/user/hand/right/input/grip/pose"},
    {g_aAim, "/user/hand/left/input/aim/pose"}, {g_aAim, "/user/hand/right/input/aim/pose"},
    {g_aHaptic, "/user/hand/left/output/haptic"}, {g_aHaptic, "/user/hand/right/output/haptic"},
  };
  std::vector<XrActionSuggestedBinding> sb;
  for (auto& x : b) sb.push_back({x.a, P(x.path)});
  XrInteractionProfileSuggestedBinding ib{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
  ib.interactionProfile = P("/interaction_profiles/oculus/touch_controller");
  ib.countSuggestedBindings = (uint32_t)sb.size(); ib.suggestedBindings = sb.data();
  XR_CHECK(xrSuggestInteractionProfileBindings(g_inst, &ib));

  for (int h = 0; h < 2; ++h) {
    XrActionSpaceCreateInfo sp{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    sp.subactionPath = g_hand[h]; sp.poseInActionSpace.orientation.w = 1.f;
    sp.action = g_aGrip; XR_CHECK(xrCreateActionSpace(g_sess, &sp, &g_gripSp[h]));
    sp.action = g_aAim;  XR_CHECK(xrCreateActionSpace(g_sess, &sp, &g_aimSp[h]));
  }
  XrSessionActionSetsAttachInfo ai{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
  ai.countActionSets = 1; ai.actionSets = &g_set;
  XR_CHECK(xrAttachSessionActionSets(g_sess, &ai));
  g_inputOk = true;
  Log("OpenXR: actions manettes Touch creees et attachees");
  return true;
}

// ---- suivi du corps (Quest 3 : epaules / coudes estimes) ----
static XrBodyTrackerFB g_body = XR_NULL_HANDLE;
static PFN_xrCreateBodyTrackerFB pxrCreateBody = nullptr;
static PFN_xrDestroyBodyTrackerFB pxrDestroyBody = nullptr;
static PFN_xrLocateBodyJointsFB pxrLocateBody = nullptr;
static void InitBody() {
  if (!g_bodyExt) return;
  xrGetInstanceProcAddr(g_inst, "xrCreateBodyTrackerFB", (PFN_xrVoidFunction*)&pxrCreateBody);
  xrGetInstanceProcAddr(g_inst, "xrDestroyBodyTrackerFB", (PFN_xrVoidFunction*)&pxrDestroyBody);
  xrGetInstanceProcAddr(g_inst, "xrLocateBodyJointsFB", (PFN_xrVoidFunction*)&pxrLocateBody);
  if (!pxrCreateBody || !pxrLocateBody) { Log("OpenXR: suivi du corps : fonctions introuvables"); return; }
  XrBodyTrackerCreateInfoFB bi{XR_TYPE_BODY_TRACKER_CREATE_INFO_FB}; bi.bodyJointSet = XR_BODY_JOINT_SET_DEFAULT_FB;
  XrResult r = pxrCreateBody(g_sess, &bi, &g_body);
  Log("OpenXR: suivi du corps (epaules/coudes) : %s (code %d)", XR_SUCCEEDED(r) ? "ACTIF" : "indisponible", (int)r);
  if (XR_FAILED(r)) g_body = XR_NULL_HANDLE;
}
static void PollBody(XrTime t) {
  if (!g_body || !pxrLocateBody) return;
  XrBodyJointLocationFB jl[XR_BODY_JOINT_COUNT_FB];
  XrBodyJointLocationsFB loc{XR_TYPE_BODY_JOINT_LOCATIONS_FB}; loc.jointCount = XR_BODY_JOINT_COUNT_FB; loc.jointLocations = jl;
  XrBodyJointsLocateInfoFB li{XR_TYPE_BODY_JOINTS_LOCATE_INFO_FB}; li.baseSpace = g_space; li.time = t;
  if (XR_FAILED(pxrLocateBody(g_body, &li, &loc)) || !loc.isActive) return;
  const int up[2] = { XR_BODY_JOINT_LEFT_ARM_UPPER_FB, XR_BODY_JOINT_RIGHT_ARM_UPPER_FB };
  const int lo[2] = { XR_BODY_JOINT_LEFT_ARM_LOWER_FB, XR_BODY_JOINT_RIGHT_ARM_LOWER_FB };
  const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT;
  for (int h = 0; h < 2; ++h) {
    if ((jl[up[h]].locationFlags & need) != need || (jl[lo[h]].locationFlags & need) != need) continue;
    g_in.bodyValid[h] = true;
    g_in.shoulder[h][0] = jl[up[h]].pose.position.x; g_in.shoulder[h][1] = jl[up[h]].pose.position.y; g_in.shoulder[h][2] = jl[up[h]].pose.position.z;
    g_in.elbow[h][0] = jl[lo[h]].pose.position.x; g_in.elbow[h][1] = jl[lo[h]].pose.position.y; g_in.elbow[h][2] = jl[lo[h]].pose.position.z;
  }
}

static float g_hapGain = 1.f;
void Xr_SetHapticGain(float g) { g_hapGain = g < 0.f ? 0.f : g; }
void Xr_Haptic(int hand, float amplitude, int ms) {
  amplitude *= g_hapGain; if (amplitude > 1.f) amplitude = 1.f; if (amplitude <= 0.f) return;
  hand &= 1; g_hapAmp[hand] = amplitude; g_hapMs[hand] = ms; InterlockedExchange(&g_hapReq[hand], 1);
}
static void ApplyHaptics() {
  for (int h = 0; h < 2; ++h) {
    if (!InterlockedExchange(&g_hapReq[h], 0) || !g_aHaptic) continue;
    XrHapticActionInfo hi{XR_TYPE_HAPTIC_ACTION_INFO}; hi.action = g_aHaptic; hi.subactionPath = g_hand[h];
    XrHapticVibration v{XR_TYPE_HAPTIC_VIBRATION};
    v.amplitude = g_hapAmp[h]; v.duration = (XrDuration)g_hapMs[h] * 1000000; v.frequency = XR_FREQUENCY_UNSPECIFIED;
    XrResult r = xrApplyHapticFeedback(g_sess, &hi, (const XrHapticBaseHeader*)&v);
    static bool logged = false; if (!logged) { logged = true; Log("OpenXR: premiere vibration manette -> %d", (int)r); }
  }
}

// ---- Stabilisation et poids des mains : les poses des manettes sont filtrees a la source (mains, armes, visee, pointeur, gestes) ----
// 1) stabilisation : passe-bas adaptatif (fort quand la main est presque immobile, quasi nul quand elle bouge vite) : supprime le tremblement ;
// 2) poids : la main suit la manette avec une inertie (arme lourde = retard plus grand), avec un ecart maximal.
static float g_stab = 0.5f, g_weight[2] = {0.f, 0.f};
void Xr_SetStabilize(float s) { g_stab = s < 0.f ? 0.f : (s > 1.f ? 1.f : s); }
void Xr_SetHandWeight(int h, float w) { g_weight[h & 1] = w < 0.f ? 0.f : (w > 1.f ? 1.f : w); }
struct HandFilt { bool ok = false; float p[3], q[4], v = 0.f, om = 0.f, wp[3], wq[4]; };
static float QAngle(const float a[4], const float b[4]) { float d = fabsf(a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3]); return d >= 1.f ? 0.f : 2.f * acosf(d); }
static void QNlerp(float o[4], const float to[4], float k) {
  const float s = (o[0]*to[0] + o[1]*to[1] + o[2]*to[2] + o[3]*to[3]) < 0.f ? -1.f : 1.f;
  float n = 0.f; for (int i = 0; i < 4; ++i) { o[i] += (to[i] * s - o[i]) * k; n += o[i] * o[i]; }
  n = sqrtf(n); if (n > 1e-6f) for (int i = 0; i < 4; ++i) o[i] /= n;
}
static void FilterPose(HandFilt& f, float p[3], float q[4], float dt, float weight, bool aiming) {
  if (!f.ok) { memcpy(f.p, p, 12); memcpy(f.q, q, 16); memcpy(f.wp, p, 12); memcpy(f.wq, q, 16); f.v = f.om = 0.f; f.ok = true; return; }
  auto alpha = [dt](float hz) { const float tau = 1.f / (6.2831853f * hz); return dt / (dt + tau); };
  if (g_stab > 0.001f) {
    const float d[3] = { p[0]-f.p[0], p[1]-f.p[1], p[2]-f.p[2] };
    const float kv = alpha(2.f);
    f.v += (sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]) / dt - f.v) * kv;
    f.om += (QAngle(f.q, q) / dt - f.om) * kv;
    float fmin = 12.f * powf(0.08f, g_stab); if (aiming) fmin *= 0.5f;   // gachette sollicitee : visee encore plus posee
    const float kp = alpha(fmin + 20.f * f.v), kq = alpha(fmin + 6.f * f.om);
    for (int i = 0; i < 3; ++i) f.p[i] += d[i] * kp;
    QNlerp(f.q, q, kq);
  } else { memcpy(f.p, p, 12); memcpy(f.q, q, 16); }
  if (weight > 0.001f) {
    const float k = 1.f - expf(-dt / (0.22f * weight));
    for (int i = 0; i < 3; ++i) f.wp[i] += (f.p[i] - f.wp[i]) * k;
    QNlerp(f.wq, f.q, k);
    const float d[3] = { f.wp[0]-f.p[0], f.wp[1]-f.p[1], f.wp[2]-f.p[2] }; const float l = sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    if (l > 0.30f) for (int i = 0; i < 3; ++i) f.wp[i] = f.p[i] + d[i] * (0.30f / l);
    const float an = QAngle(f.wq, f.q); if (an > 1.2f) QNlerp(f.wq, f.q, 1.f - 1.2f / an);
  } else { memcpy(f.wp, f.p, 12); memcpy(f.wq, f.q, 16); }
  memcpy(p, f.wp, 12); memcpy(q, f.wq, 16);
}

static void PollInput(XrTime t) {
  if (!g_inputOk) return;
  static HandFilt fAim[2], fGrip[2]; static XrTime lastT = 0;
  float dt = lastT ? (float)((t - lastT) * 1e-9) : 0.f; lastT = t;
  if (dt > 0.2f) for (int h = 0; h < 2; ++h) fAim[h].ok = fGrip[h].ok = false;   // pause, chargement : on repart de la pose reelle
  if (dt < 0.001f) dt = 0.001f;
  ApplyHaptics();
  XrActiveActionSet as{g_set, XR_NULL_PATH};
  XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO}; si.countActiveActionSets = 1; si.activeActionSets = &as;
  XrResult r = xrSyncActions(g_sess, &si);
  g_in = VrInput{};
  if (XR_FAILED(r) || r == XR_SESSION_NOT_FOCUSED) return;
  g_in.valid = true;
  for (int h = 0; h < 2; ++h) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO}; gi.subactionPath = g_hand[h];
    gi.action = g_aStick; XrActionStateVector2f sv{XR_TYPE_ACTION_STATE_VECTOR2F};
    if (XR_SUCCEEDED(xrGetActionStateVector2f(g_sess, &gi, &sv)) && sv.isActive) { g_in.stick[h][0] = sv.currentState.x; g_in.stick[h][1] = sv.currentState.y; }
    XrActionStateFloat fv{XR_TYPE_ACTION_STATE_FLOAT};
    gi.action = g_aTrig; if (XR_SUCCEEDED(xrGetActionStateFloat(g_sess, &gi, &fv)) && fv.isActive) g_in.trigger[h] = fv.currentState;
    gi.action = g_aSqz;  fv = {XR_TYPE_ACTION_STATE_FLOAT}; if (XR_SUCCEEDED(xrGetActionStateFloat(g_sess, &gi, &fv)) && fv.isActive) g_in.squeeze[h] = fv.currentState;
    XrActionStateBoolean bv{XR_TYPE_ACTION_STATE_BOOLEAN};
    gi.action = g_aPrim; if (XR_SUCCEEDED(xrGetActionStateBoolean(g_sess, &gi, &bv)) && bv.isActive) g_in.primary[h] = bv.currentState;
    gi.action = g_aSec;  bv = {XR_TYPE_ACTION_STATE_BOOLEAN}; if (XR_SUCCEEDED(xrGetActionStateBoolean(g_sess, &gi, &bv)) && bv.isActive) g_in.secondary[h] = bv.currentState;
    gi.action = g_aThumbClk; bv = {XR_TYPE_ACTION_STATE_BOOLEAN}; if (XR_SUCCEEDED(xrGetActionStateBoolean(g_sess, &gi, &bv)) && bv.isActive) g_in.thumbClick[h] = bv.currentState;
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if (XR_SUCCEEDED(xrLocateSpace(g_aimSp[h], g_space, t, &loc)) && (loc.locationFlags & need) == need) {
      g_in.poseValid[h] = true;
      g_in.pos[h][0] = loc.pose.position.x; g_in.pos[h][1] = loc.pose.position.y; g_in.pos[h][2] = loc.pose.position.z;
      g_in.quat[h][0] = loc.pose.orientation.x; g_in.quat[h][1] = loc.pose.orientation.y; g_in.quat[h][2] = loc.pose.orientation.z; g_in.quat[h][3] = loc.pose.orientation.w;
      FilterPose(fAim[h], g_in.pos[h], g_in.quat[h], dt, g_weight[h], g_in.trigger[h] > 0.1f);
    } else fAim[h].ok = false;
    XrSpaceLocation gl{XR_TYPE_SPACE_LOCATION};
    if (g_gripSp[h] && XR_SUCCEEDED(xrLocateSpace(g_gripSp[h], g_space, t, &gl)) && (gl.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
      g_in.gripValid[h] = true;
      g_in.gripPos[h][0] = gl.pose.position.x; g_in.gripPos[h][1] = gl.pose.position.y; g_in.gripPos[h][2] = gl.pose.position.z;
      g_in.gripQuat[h][0] = gl.pose.orientation.x; g_in.gripQuat[h][1] = gl.pose.orientation.y; g_in.gripQuat[h][2] = gl.pose.orientation.z; g_in.gripQuat[h][3] = gl.pose.orientation.w;
      FilterPose(fGrip[h], g_in.gripPos[h], g_in.gripQuat[h], dt, g_weight[h], g_in.trigger[h] > 0.1f);
    } else fGrip[h].ok = false;
  }
  XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO}; gi.action = g_aMenu;
  XrActionStateBoolean bv{XR_TYPE_ACTION_STATE_BOOLEAN};
  if (XR_SUCCEEDED(xrGetActionStateBoolean(g_sess, &gi, &bv)) && bv.isActive) g_in.menu = bv.currentState;
  PollBody(t);
}

bool Xr_GetInput(VrInput* out) { *out = g_in; return g_in.valid; }


// ---- Pointage : plan courant (menu fixe en mode quad, HUD gele dans la piece en mode monde) + rayon visible ----
static void DestroySc(Sc& s);
static bool EnsureSc(Sc& s, UINT w, UINT h, const char* tag);
struct V3 { float x, y, z; };
static V3 Rot(const float q[4], V3 v) {   // q * v (quaternion x y z w)
  float x = q[0], y = q[1], z = q[2], w = q[3];
  V3 t = { 2*(y*v.z - z*v.y), 2*(z*v.x - x*v.z), 2*(x*v.y - y*v.x) };
  return { v.x + w*t.x + (y*t.z - z*t.y), v.y + w*t.y + (z*t.x - x*t.z), v.z + w*t.z + (x*t.y - y*t.x) };
}
static V3 Cross(V3 a, V3 b) { return { a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x }; }
static float Dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V3 Norm(V3 a) { float l = sqrtf(Dot(a, a)); return l > 1e-6f ? V3{a.x/l, a.y/l, a.z/l} : V3{0, 0, 1}; }
static void QuatFromBasis(V3 x, V3 y, V3 z, float q[4]) {   // colonnes x,y,z
  float m00 = x.x, m10 = x.y, m20 = x.z, m01 = y.x, m11 = y.y, m21 = y.z, m02 = z.x, m12 = z.y, m22 = z.z;
  float tr = m00 + m11 + m22;
  if (tr > 0) { float S = sqrtf(tr + 1.f) * 2; q[3] = 0.25f*S; q[0] = (m21 - m12)/S; q[1] = (m02 - m20)/S; q[2] = (m10 - m01)/S; }
  else if (m00 > m11 && m00 > m22) { float S = sqrtf(1.f + m00 - m11 - m22) * 2; q[3] = (m21 - m12)/S; q[0] = 0.25f*S; q[1] = (m01 + m10)/S; q[2] = (m02 + m20)/S; }
  else if (m11 > m22) { float S = sqrtf(1.f + m11 - m00 - m22) * 2; q[3] = (m02 - m20)/S; q[0] = (m01 + m10)/S; q[1] = 0.25f*S; q[2] = (m12 + m21)/S; }
  else { float S = sqrtf(1.f + m22 - m00 - m11) * 2; q[3] = (m10 - m01)/S; q[0] = (m02 + m20)/S; q[1] = (m12 + m21)/S; q[2] = 0.25f*S; }
}

static void QMul(const float a[4], const float b[4], float o[4]) {
  o[0] = a[3]*b[0] + a[0]*b[3] + a[1]*b[2] - a[2]*b[1];
  o[1] = a[3]*b[1] - a[0]*b[2] + a[1]*b[3] + a[2]*b[0];
  o[2] = a[3]*b[2] + a[0]*b[1] - a[1]*b[0] + a[2]*b[3];
  o[3] = a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2];
}
// Rotation autour de l'axe de visee qui annule l'inclinaison de la tete (roulis) : le HUD reste a l'horizontale.
static void RollCorrection(float qz[4]) {
  qz[0] = qz[1] = 0.f; qz[2] = 0.f; qz[3] = 1.f;
  if (!g_headValid) return;
  const float* q = g_headQuat;
  V3 f = Rot(q, {0, 0, -1});
  V3 wu = { -f.y * f.x, 1.f - f.y * f.y, -f.y * f.z };            // "haut" du monde projete perpendiculairement au regard
  if (Dot(wu, wu) < 1e-4f) return;                                // regard vertical : pas de reference
  float qc[4] = { -q[0], -q[1], -q[2], q[3] };
  V3 w = Rot(qc, Norm(wu));                                       // dans le repere de la tete
  float th = atan2f(-w.x, w.y);
  qz[2] = sinf(th * 0.5f); qz[3] = cosf(th * 0.5f);
}

static bool g_pointing = false; static int g_ptrHand = 1;
static bool g_hudFrozen = false, g_frozenMenu = false; static float g_frozenC[3] = {}, g_hudFrozenQuat[4] = {0,0,0,1};
static float g_aspect = 9.f / 16.f;
static float g_menuDist = 2.2f, g_menuWidth = 4.0f; static bool g_menuCurved = true;
static bool g_winFixed = true;   // menu de demarrage et calibrage : direction du recentrage Meta (avant de l espace LOCAL) ; pause et inventaire : face au joueur
static bool g_everInGame = false;   // une partie a deja ete lancee : les menus sont alors des menus de pause (face au joueur) ; sinon menu de demarrage (direction Meta)
static bool WinFixedNow() { return g_winFixed && !g_everInGame; }
static float HeadYawNow() { const float x = g_headQuat[0], y = g_headQuat[1], z = g_headQuat[2], w = g_headQuat[3]; return atan2f(2.f * (x * z + y * w), 1.f - 2.f * (x * x + y * y)); }
static Sc g_scLine; static bool g_lineFilled = false;

// Surface pointable : plan plat (c = centre du plan) ou portion de cylindre vertical (c = centre du cylindre, rayon R, angle theta).
// x,y,n = base de la pose (n = +Z local ; le contenu est vers -n). W = largeur a plat, H = hauteur.
struct Plane { V3 c, x, y, n; float W, H; bool cyl; float R, theta; };

static void FinishSurface(Plane* p, V3 center, V3 x, V3 y, V3 n, float dist, float width, bool curved) {
  p->x = x; p->y = y; p->n = n; p->W = width; p->H = width * g_aspect;
  p->cyl = curved && g_cylOk;
  if (p->cyl) { p->c = center; p->R = dist; p->theta = 2.f * atanf(width / (2.f * dist)); }
  else { p->c = { center.x - n.x * dist, center.y - n.y * dist, center.z - n.z * dist }; p->R = 0.f; p->theta = 0.f; }
}
static bool CurrentPlane(Plane* p) {
  if (!Xr_StereoActive()) {   // mode menu : surface fixe dans la piece
    if (!g_menuPlaced) return false;
    V3 head = { g_menuHead[0], g_menuHead[1], g_menuHead[2] };
    FinishSurface(p, head, { cosf(g_menuYaw), 0.f, -sinf(g_menuYaw) }, { 0.f, 1.f, 0.f }, { sinf(g_menuYaw), 0.f, cosf(g_menuYaw) }, g_menuDist, g_menuWidth, g_menuCurved);
    return true;
  }
  if (!g_hudFrozen) return false;
  float dist = g_frozenMenu ? g_menuDist : g_hudDist, width = g_frozenMenu ? g_menuWidth : g_hudWidth * g_pointScale;
  FinishSurface(p, { g_frozenC[0], g_frozenC[1], g_frozenC[2] }, Rot(g_hudFrozenQuat, {1, 0, 0}), Rot(g_hudFrozenQuat, {0, 1, 0}), Rot(g_hudFrozenQuat, {0, 0, 1}), dist, width, g_menuCurved);
  return true;
}

static V3 Add3(V3 a, V3 b, float k) { return { a.x + b.x*k, a.y + b.y*k, a.z + b.z*k }; }

// Intersection du rayon de la manette avec la surface. nrm = normale au point d'impact (vers le joueur).
static bool RayPlane(int hand, const Plane& pl, float* u, float* v, V3* org, V3* dir, float* t, V3* nrm = nullptr) {
  if (!g_in.valid || !g_in.poseValid[hand]) return false;
  V3 o = { g_in.pos[hand][0], g_in.pos[hand][1], g_in.pos[hand][2] };
  V3 d = Rot(g_in.quat[hand], {0, 0, -1});
  float tt;
  if (!pl.cyl) {
    float denom = Dot(d, pl.n);
    if (fabsf(denom) < 1e-4f) return false;
    tt = Dot({pl.c.x - o.x, pl.c.y - o.y, pl.c.z - o.z}, pl.n) / denom;
    if (tt <= 0.f || tt > 12.f) return false;
    V3 hit = { o.x + d.x*tt - pl.c.x, o.y + d.y*tt - pl.c.y, o.z + d.z*tt - pl.c.z };
    *u = Dot(hit, pl.x) / pl.W + 0.5f; *v = 0.5f - Dot(hit, pl.y) / pl.H;
    if (nrm) *nrm = pl.n;
  } else {
    V3 rel = { o.x - pl.c.x, o.y - pl.c.y, o.z - pl.c.z };
    V3 lo = { Dot(rel, pl.x), Dot(rel, pl.y), Dot(rel, pl.n) }, ld = { Dot(d, pl.x), Dot(d, pl.y), Dot(d, pl.n) };
    float A = ld.x*ld.x + ld.z*ld.z, B = 2.f * (lo.x*ld.x + lo.z*ld.z), C = lo.x*lo.x + lo.z*lo.z - pl.R*pl.R;
    if (A < 1e-6f) return false;
    float disc = B*B - 4.f*A*C; if (disc < 0.f) return false;
    float sq = sqrtf(disc), t1 = (-B - sq) / (2.f*A), t2 = (-B + sq) / (2.f*A);
    tt = C < 0.f ? t2 : (t1 > 0.f ? t1 : t2);
    if (tt <= 0.f || tt > 12.f) return false;
    V3 p = { lo.x + ld.x*tt, lo.y + ld.y*tt, lo.z + ld.z*tt };
    if (p.z >= 0.f) return false;                            // derriere le joueur
    float ang = atan2f(p.x, -p.z);
    *u = ang / pl.theta + 0.5f; *v = 0.5f - p.y / pl.H;
    if (nrm) { V3 nl = Norm({ -p.x, 0.f, -p.z }); *nrm = { pl.x.x*nl.x + pl.n.x*nl.z, pl.x.y*nl.x + pl.n.y*nl.z, pl.x.z*nl.x + pl.n.z*nl.z }; }
  }
  *org = o; *dir = d; *t = tt; return true;
}
static bool PointerHit(int hand, float* u, float* v, V3* org, V3* dir, float* t, Plane* pl) {
  if (!CurrentPlane(pl)) return false;
  return RayPlane(hand, *pl, u, v, org, dir, t);
}
// Panneau de reglages VR : plan plat a droite de la surface courante, legerement devant ; bouton replie ou panneau ouvert,
// tous deux ancres en haut a gauche d'un meme emplacement (haut a +0.5 m au-dessus du centre de la surface).
static bool PanelPlane(Plane* p) {
  if (!g_pointing || !Ui_Visible()) return false;
  Plane b; if (!CurrentPlane(&b)) return false;
  float pw = b.W * 0.34f * UI_W / 800.f, k = pw / (float)UI_W;          // metres par pixel de texture
  int vw, vh; Ui_ViewSize(&vw, &vh);
  float W = vw * k, H = vh * k, fullH = UI_H * k;
  p->cyl = false; p->R = p->theta = 0.f; p->W = W; p->H = H; p->y = b.y;
  V3 center;   // centre de l'emplacement complet (panneau ouvert)
  if (b.cyl) {
    float a0 = atanf(0.34f * b.W / b.R), r = b.R - 0.06f;
    p->x = Add3({b.x.x * cosf(a0), b.x.y * cosf(a0), b.x.z * cosf(a0)}, b.n, sinf(a0));
    p->n = Add3({b.x.x * -sinf(a0), b.x.y * -sinf(a0), b.x.z * -sinf(a0)}, b.n, cosf(a0));
    center = Add3(Add3(b.c, b.x, r * sinf(a0)), b.n, -r * cosf(a0));
  } else {
    p->x = b.x; p->n = b.n;
    center = Add3(Add3(b.c, b.x, b.W * 0.34f), b.n, 0.06f);
  }
  float topY = 0.5f, leftX = -pw * 0.5f;                  // coin haut-gauche de l'emplacement
  // centre de la partie visible = coin + (W/2, -H/2)
  p->c = Add3(Add3(center, p->x, leftX + W * 0.5f), p->y, topY - H * 0.5f);
  (void)fullH;
  return true;
}
bool Xr_UiPointer(int hand, float* u, float* v) {
  Plane p; V3 o, d; float t;
  if (!PanelPlane(&p) || !RayPlane(hand, p, u, v, &o, &d, &t)) return false;
  return *u >= 0.f && *u <= 1.f && *v >= 0.f && *v <= 1.f;
}

// Couche OpenXR (quad ou cylindre) pour une surface.
static const XrCompositionLayerBaseHeader* SurfaceLayer(const Plane& p, XrCompositionLayerQuad& q, XrCompositionLayerCylinderKHR& c,
                                                        XrSwapchain sc, int w, int h, XrCompositionLayerFlags flags) {
  float qq[4]; QuatFromBasis(p.x, p.y, p.n, qq);
  if (p.cyl) {
    c = XrCompositionLayerCylinderKHR{XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
    c.layerFlags = flags; c.space = g_space; c.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    c.subImage.swapchain = sc; c.subImage.imageRect = { {0, 0}, {w, h} };
    c.pose.orientation = { qq[0], qq[1], qq[2], qq[3] }; c.pose.position = { p.c.x, p.c.y, p.c.z };
    c.radius = p.R; c.centralAngle = p.theta; c.aspectRatio = (p.theta * p.R) / p.H;
    return (const XrCompositionLayerBaseHeader*)&c;
  }
  q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.layerFlags = flags; q.space = g_space; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
  q.subImage.swapchain = sc; q.subImage.imageRect = { {0, 0}, {w, h} };
  q.pose.orientation = { qq[0], qq[1], qq[2], qq[3] }; q.pose.position = { p.c.x, p.c.y, p.c.z };
  q.size = { p.W, p.H };
  return (const XrCompositionLayerBaseHeader*)&q;
}

static XrCompositionLayerQuad g_uiQ; static Sc g_scUi; static UINT32* g_uiPx = nullptr;
static uint32_t AddUiLayer(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  Plane p; if (!PanelPlane(&p)) return n;
  if (!g_scUi.h && !EnsureSc(g_scUi, UI_W, UI_H, "reglages VR")) return n;
  if (!g_uiPx) g_uiPx = new UINT32[UI_W * UI_H];
  static bool first = true;
  if (Ui_Render(g_uiPx) || first) {
    first = false;
    uint32_t idx = 0;
    if (XR_SUCCEEDED(AcquireImage(g_scUi, &idx))) {
      XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
      if (XR_SUCCEEDED(xrWaitSwapchainImage(g_scUi.h, &wi))) ctx->UpdateSubresource(g_scUi.img[idx].texture, 0, nullptr, g_uiPx, UI_W * 4, 0);
      xrReleaseSwapchainImage(g_scUi.h, nullptr);
    }
  }
  XrCompositionLayerCylinderKHR dummy; int vw, vh; Ui_ViewSize(&vw, &vh);
  layers[n++] = SurfaceLayer(p, g_uiQ, dummy, g_scUi.h, vw, vh, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
  return n;
}

bool Xr_MenuPointer(int hand, float* u, float* v) { V3 o, d; float t; Plane pl; return PointerHit(hand, u, v, &o, &d, &t, &pl); }

void Xr_SetPointing(bool on, int hand, bool menuKind) {
  g_ptrHand = hand & 1;
  if (on && !g_hudFrozen && Xr_StereoActive() && g_headValid) {   // gele le HUD dans la piece pendant le pointage
    for (int i = 0; i < 3; ++i) g_frozenC[i] = g_headPos[i];
    { float yw = WinFixedNow() ? 0.f : HeadYawNow(); QuatFromBasis({ cosf(yw), 0.f, -sinf(yw) }, { 0.f, 1.f, 0.f }, { sinf(yw), 0.f, cosf(yw) }, g_hudFrozenQuat); }   // pause et inventaire : face au joueur a l ouverture, lacet seul (droite, ni inclinaison ni roulis)
    g_frozenMenu = menuKind;
    g_hudFrozen = true;
  }
  if (!on || !Xr_StereoActive()) g_hudFrozen = false;
  g_pointing = on;
}
void Xr_SetEverInGame(bool on) { g_everInGame = on; }
void Xr_SetWindowsFixedDir(bool fixed) { if (fixed != g_winFixed) { g_winFixed = fixed; g_menuPlaced = false; } }
void Xr_SetMenuLayout(float distance, float width, bool curved) {
  if (distance > 0.3f) g_menuDist = distance;
  if (width > 0.3f) g_menuWidth = width;
  g_menuCurved = curved;
}

// Rayon de pointage / visee : 2 bandes croisees texturees (coeur fin blanc, halo gris argent doux, effile vers le bout,
// apparition pres de la main et fondu a l'extremite) + petit point lumineux rond a l'impact (menus seulement).
// Couleurs du HUD (blanc-gris).
static const UINT RAY_W = 32, RAY_H = 256, DOT_S = 32;
static Sc g_scDot; static bool g_dotFilled = false;
static XrCompositionLayerQuad g_lineQ[3];
static bool FillSc(ID3D11DeviceContext* ctx, Sc& sc, const UINT32* px, UINT w) {
  uint32_t idx = 0; bool ok = false;
  if (XR_SUCCEEDED(AcquireImage(sc, &idx))) {
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
    if (XR_SUCCEEDED(xrWaitSwapchainImage(sc.h, &wi))) { ctx->UpdateSubresource(sc.img[idx].texture, 0, nullptr, px, w * 4, 0); ok = true; }
    xrReleaseSwapchainImage(sc.h, nullptr);
  }
  return ok;
}
// pixel BGRA pre-multiplie : coeur (ivoire) melange au halo (ambre) selon c, opacite a
static UINT32 RayPx(float c, float a) {
  if (a <= 0.f) return 0;
  if (a > 1.f) a = 1.f; if (c > 1.f) c = 1.f;
  const float r = 150.f + (236.f - 150.f) * c, g = 153.f + (237.f - 153.f) * c, bl = 158.f + (240.f - 158.f) * c;   // gris argent -> blanc (couleur du HUD)
  UINT32 A = (UINT32)(a * 255.f + 0.5f);
  return (A << 24) | ((UINT32)(r * a) << 16) | ((UINT32)(g * a) << 8) | (UINT32)(bl * a);
}
static uint32_t DrawRay(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n, V3 o, V3 d, float t, V3 nrm, bool dot) {
  if (!g_scLine.h && !EnsureSc(g_scLine, RAY_W, RAY_H, "pointeur")) return n;
  if (!g_lineFilled) {
    static UINT32 px[RAY_W * RAY_H];
    for (UINT y = 0; y < RAY_H; ++y) {
      const float s = 1.f - (y + 0.5f) / RAY_H;            // 0 = pres de la main (bas de l'image), 1 = bout du rayon (haut)
      const float coreW = 0.16f - 0.10f * s, glowW = 0.95f - 0.55f * s;   // demi-largeurs (fraction de la bande), effilees
      float fade = s < 0.04f ? s / 0.04f : 1.f;           // apparition au sortir de la main
      if (s > 0.6f) { float k = (1.f - s) / 0.4f; fade *= k * k; }   // fondu doux vers l'extremite
      for (UINT x = 0; x < RAY_W; ++x) {
        const float u = fabsf((x + 0.5f) / RAY_W * 2.f - 1.f);
        float core = u < coreW ? 1.f - (u / coreW) * (u / coreW) : 0.f;
        float glow = u < glowW ? (1.f - u / glowW) : 0.f; glow *= glow * 0.45f;
        float a = (core + glow * (1.f - core)) * fade;
        px[y * RAY_W + x] = RayPx(core, a);
      }
    }
    g_lineFilled = FillSc(ctx, g_scLine, px, RAY_W);
    if (!g_lineFilled) return n;
  }
  if (dot && !g_dotFilled) {
    if (!g_scDot.h && !EnsureSc(g_scDot, DOT_S, DOT_S, "point d'impact")) dot = false;
    else {
      static UINT32 px[DOT_S * DOT_S];
      for (UINT y = 0; y < DOT_S; ++y) for (UINT x = 0; x < DOT_S; ++x) {
        float dx = (x + 0.5f) / DOT_S * 2.f - 1.f, dy = (y + 0.5f) / DOT_S * 2.f - 1.f, r = sqrtf(dx * dx + dy * dy);
        float core = r < 0.28f ? 1.f - (r / 0.28f) * (r / 0.28f) : 0.f;
        float glow = r < 1.f ? (1.f - r) : 0.f; glow *= glow * 0.6f;
        px[y * DOT_S + x] = RayPx(core, core + glow * (1.f - core));
      }
      g_dotFilled = FillSc(ctx, g_scDot, px, DOT_S);
      if (!g_dotFilled) dot = false;
    }
  }
  const float start = 0.06f, len = fmaxf(t - start, 0.05f), wd = 0.011f;
  V3 up = fabsf(d.y) > 0.95f ? V3{1, 0, 0} : V3{0, 1, 0};
  V3 x1 = Norm(Cross(d, up)), x2 = Cross(x1, d);
  V3 mid = { o.x + d.x*(start + len*0.5f), o.y + d.y*(start + len*0.5f), o.z + d.z*(start + len*0.5f) };
  for (int k = 0; k < (dot ? 3 : 2); ++k) {
    XrCompositionLayerQuad& q = g_lineQ[k]; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    q.space = g_space; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    float qq[4];
    if (k < 2) {
      q.subImage.swapchain = g_scLine.h; q.subImage.imageRect = { {0, 0}, {(int32_t)RAY_W, (int32_t)RAY_H} };
      V3 xa = k == 0 ? x1 : x2; V3 za = Cross(xa, d);
      QuatFromBasis(xa, d, za, qq); q.pose.position = { mid.x, mid.y, mid.z }; q.size = { wd, len };
    } else {   // point d'impact rond, legerement devant le plan
      q.subImage.swapchain = g_scDot.h; q.subImage.imageRect = { {0, 0}, {(int32_t)DOT_S, (int32_t)DOT_S} };
      V3 xd = Norm(Cross(V3{0, 1, 0}, nrm)), yd = Cross(nrm, xd);
      QuatFromBasis(xd, yd, nrm, qq);
      q.pose.position = { o.x + d.x*t + nrm.x*0.003f, o.y + d.y*t + nrm.y*0.003f, o.z + d.z*t + nrm.z*0.003f }; q.size = { 0.022f, 0.022f };
    }
    q.pose.orientation = { qq[0], qq[1], qq[2], qq[3] };
    layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  }
  return n;
}

static uint32_t AddPointerLayers(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (!g_pointing) return n;
  n = AddUiLayer(ctx, layers, n);
  float u, v, t; V3 o, d, nrm{0, 0, 1}; Plane pl;
  bool gameHit = CurrentPlane(&pl) && RayPlane(g_ptrHand, pl, &u, &v, &o, &d, &t, &nrm);
  { Plane pp; float pu, pv, pt; V3 po, pd, pn;   // le panneau de reglages, s'il est vise, devient la cible du rayon
    if (PanelPlane(&pp) && RayPlane(g_ptrHand, pp, &pu, &pv, &po, &pd, &pt, &pn) && pu >= 0.f && pu <= 1.f && pv >= 0.f && pv <= 1.f) { pl = pp; t = pt; o = po; d = pd; nrm = pn; gameHit = true; } }
  if (!gameHit) return n;
  return DrawRay(ctx, layers, n, o, d, t + 0.02f, nrm, true);   // le fondu de l'extremite tombe sur le point d'impact
}

// Visee : rayon de la main droite (longueur fixe) tant que la gachette est enfoncee.
static bool g_aiming = false;
static int g_aimHandX = 1;
static bool g_aimLine = false;
void Xr_SetAiming(bool on, int hand, bool line) { g_aiming = on; g_aimHandX = hand; g_aimLine = line; }
// Axe de l'arc : de la main droite (corde) vers la main gauche (arc). o = main gauche, q = orientation (avant = -Z) vers cet axe.
bool Xr_BowAim(float o[3], float d[3], float q[4]) {
  if (!g_in.valid || !g_in.poseValid[0] || !g_in.poseValid[1]) return false;
  float v[3] = { g_in.pos[0][0]-g_in.pos[1][0], g_in.pos[0][1]-g_in.pos[1][1], g_in.pos[0][2]-g_in.pos[1][2] };
  float l = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
  if (l < 0.05f) return false;
  for (int i = 0; i < 3; ++i) { d[i] = v[i] / l; o[i] = g_in.pos[0][i]; }
  { float ao[3], ad[3]; if (View_BowAxisXr(ao, ad)) for (int i = 0; i < 3; ++i) { o[i] = ao[i]; d[i] = ad[i]; } }   // axe reel de la fleche (visee, tir et ligne identiques)
  if (Input_LensLift()) {   // loupe : visee relevee de 7 degres, pour que la main et l'arc ne soient plus devant la cible
    const float flat = sqrtf(d[0]*d[0] + d[2]*d[2]);
    if (flat > 0.05f) {
      const float el = fminf(atan2f(d[1], flat) + 7.f * 0.0174533f, 1.55f), k = cosf(el) / flat;   // y = haut en OpenXR
      d[0] *= k; d[2] *= k; d[1] = sinf(el);
    }
  }
  float w = 1.f - d[2];   // arc le plus court de (0,0,-1) vers d : axe = (dy, -dx, 0), w = 1 + a.d
  if (w < 1e-4f) { q[0] = 0; q[1] = 1; q[2] = 0; q[3] = 0; return true; }
  float qx = d[1], qy = -d[0], qz = 0.f, n = sqrtf(qx*qx + qy*qy + qz*qz + w*w);
  q[0] = qx / n; q[1] = qy / n; q[2] = qz / n; q[3] = w / n;
  return true;
}
bool Xr_LensRay(float o[3], float d[3]) {
  if (!g_in.valid || !g_in.poseValid[0]) return false;
  const V3 f = Rot(g_in.quat[0], {0, 0, -1});
  o[0] = g_in.pos[0][0]; o[1] = g_in.pos[0][1]; o[2] = g_in.pos[0][2]; d[0] = f.x; d[1] = f.y; d[2] = f.z;
  float bo[3], bd[3], bq[4];
  if (g_in.trigger[1] > 0.2f && Xr_BowAim(bo, bd, bq)) for (int i = 0; i < 3; ++i) { o[i] = bo[i]; d[i] = bd[i]; }
  return true;
}
static uint32_t AddAimLayers(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (!g_aiming || !g_in.valid || !g_in.poseValid[g_aimHandX]) return n;
  const int h = g_aimHandX;
  V3 o = { g_in.pos[h][0], g_in.pos[h][1], g_in.pos[h][2] }, d = Rot(g_in.quat[h], {0, 0, -1});
  if (g_aimLine) { float bo[3], bd[3], bq[4]; if (Xr_BowAim(bo, bd, bq)) { o = { bo[0], bo[1], bo[2] }; d = { bd[0], bd[1], bd[2] }; } }
  return DrawRay(ctx, layers, n, o, d, 5.0f, { -d.x, -d.y, -d.z }, false);   // visee : pas de point au bout
}

// ---- Jauges PV / mana sur le dos de la main gauche : anneau creux (gauche = PV, droite = mana), valeurs ecrites le long de l'anneau ----
static const UINT WR_W = 384, WR_H = 384;
static Sc g_scWrist; static XrCompositionLayerQuad g_wristQ; static bool g_wristReady = false;
static bool g_wristShow = false; static float g_wHp = 0, g_wMaxHp = 100, g_wMana = 0, g_wMaxMana = 100;
static float g_wPos[3] = { -0.025f, -0.06f, -0.08f }, g_wWidth = 0.08f, g_wRot[3] = { 160.f, 90.f, 0.f };
static float g_wHpGlow = 0.f, g_wManaGlow = 0.f;   // alertes : PV bas (lueur rouge pulsee 0..1), mana basse (lueur bleue 0..1)
void Xr_SetWristAlert(float hpGlow, float manaGlow) { g_wHpGlow = hpGlow; g_wManaGlow = manaGlow; }
static bool g_wShield = false;
void Xr_SetWristShield(bool on) { g_wShield = on; }
void Xr_SetWristStats(bool show, float hp, float maxHp, float mana, float maxMana) {
  g_wristShow = show; g_wHp = hp; g_wMaxHp = maxHp; g_wMana = mana; g_wMaxMana = maxMana;
}
void Xr_SetWristLayout(float x, float y, float z, float width, float rx, float ry, float rz) {
  g_wPos[0] = x * 0.01f; g_wPos[1] = y * 0.01f; g_wPos[2] = z * 0.01f;
  if (width > 1.f) g_wWidth = width * 0.01f;
  g_wRot[0] = rx; g_wRot[1] = ry; g_wRot[2] = rz;
}
// geometrie de l'anneau (pixels) ; angles en degres, sens horaire depuis le haut (0 = haut, 90 = droite, 180 = bas, 270 = gauche)
static const float RG_C = WR_W * 0.5f, RG_B1 = WR_W * 0.5f - 3.f, RG_B0 = RG_B1 - 18.f, RG_OUT = RG_B0 - 5.f, RG_IN = RG_OUT - 70.f, RG_GAP = 5.f;
static const float RG_IL = RG_IN - 9.f;   // filet argent interieur decoratif
// Ecrit txt le long du cercle de rayon r, centre sur l'angle a0 (sens horaire, haut des lettres vers l'exterieur).
static void ArcText(HDC dc, const char* txt, float a0, float r, int h) {
  const float d2r = 3.14159265f / 180.f;
  float w[64]; float total = 0.f; int nch = 0;
  HFONT f0 = theme::MakeFont(h, true);
  HGDIOBJ old = SelectObject(dc, f0);
  for (; txt[nch] && nch < 63; ++nch) { SIZE sz; GetTextExtentPoint32A(dc, &txt[nch], 1, &sz); w[nch] = (float)sz.cx; total += w[nch]; }
  SelectObject(dc, old); DeleteObject(f0);
  float a = a0 - (total / r) / d2r * 0.5f;                       // angle du debut du texte
  for (int i = 0; i < nch; ++i) {
    float ac = a + (w[i] * 0.5f / r) / d2r;                        // centre du caractere
    int esc = (int)lroundf(-ac * 10.f); esc %= 3600; if (esc < 0) esc += 3600;
    HFONT f = theme::MakeFont(h, true, false, esc);
    HGDIOBJ o2 = SelectObject(dc, f);
    float rb = r - h * 0.33f;                                       // ligne de base cote interieur : lettres centrees dans la bande
    int x = (int)lroundf(RG_C + rb * sinf(ac * d2r)), y = (int)lroundf(RG_C - rb * cosf(ac * d2r));
    TextOutA(dc, x, y, &txt[i], 1);
    SelectObject(dc, o2); DeleteObject(f);
    a += (w[i] / r) / d2r;
  }
}
// palette de l'anneau (PV / mana par defaut ; l'epee la remplace pour sa propre jauge) : moitie gauche, moitie droite, teinte d'alerte, cible d'eclat
static const BYTE* g_pL = theme::HP; static const BYTE* g_pLd = theme::HP_DARK; static const BYTE* g_pR = theme::MANA; static const BYTE* g_pRd = theme::MANA_DARK;
static BYTE g_gL[3] = { 255, 60, 45 }, g_gR[3] = { 90, 180, 255 }, g_tL[3] = { 255, 150, 120 }, g_tR[3] = { 150, 220, 255 };
static void DrawRing(UINT32* px, HDC dc, UINT32* mask, float hpFrac, float manaFrac, const char* hpTxt, const char* manaTxt, float hpGlow, float manaGlow) {
  auto clamp01 = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
  hpFrac = clamp01(hpFrac); manaFrac = clamp01(manaFrac);
  const float span = 180.f - 2.f * RG_GAP;                         // chaque moitie, moins les interstices haut et bas
  const float hpEnd = 180.f + RG_GAP + span * hpFrac;               // PV : du bas vers le haut par la gauche (180 -> 360)
  const float mnEnd = 180.f - RG_GAP - span * manaFrac;             // mana : du bas vers le haut par la droite (180 -> 0)
  static float* geoR = nullptr; static float* geoA = nullptr;          // rayon / angle de chaque pixel, calcules une seule fois
  if (!geoR) {
    geoR = new float[WR_W * WR_H]; geoA = new float[WR_W * WR_H];
    for (UINT y = 0; y < WR_H; ++y) for (UINT x = 0; x < WR_W; ++x) {
      float dx = x + 0.5f - RG_C, dy = y + 0.5f - RG_C; geoR[y * WR_W + x] = sqrtf(dx * dx + dy * dy);
      float a = atan2f(dx, -dy) * 57.29578f; if (a < 0.f) a += 360.f; geoA[y * WR_W + x] = a;   // 0 = haut, sens horaire
    }
  }
  for (UINT y = 0; y < WR_H; ++y) for (UINT x = 0; x < WR_W; ++x) {
    const float r = geoR[y * WR_W + x], ang = geoA[y * WR_W + x];
    auto put = [&](float a, float rr, float gg, float bb) {
      px[y * WR_W + x] = a <= 0.f ? 0 : ((UINT32)(a * 255.f) << 24) | ((UINT32)(rr * a) << 16) | ((UINT32)(gg * a) << 8) | (UINT32)(bb * a); };
    auto mixc = [](float& rr, float& gg, float& bb, const BYTE* c, float t) { rr += (c[0] - rr) * t; gg += (c[1] - gg) * t; bb += (c[2] - bb) * t; };
    if (r >= RG_B0 - 1.5f) {   // bordure tressee argent (style de l'inventaire), teintee par l'alerte du cote concerne
      float cv = fminf(RG_B1 + 1.f - r, 1.f); if (cv <= 0.f) { px[y * WR_W + x] = 0; continue; }
      float rr = theme::CELL[0], gg = theme::CELL[1], bb = theme::CELL[2], a = 0.72f;
      const float mid = (RG_B0 + RG_B1) * 0.5f, amp = (RG_B1 - RG_B0) * 0.5f - 3.f, ph = ang * (3.14159265f / 180.f) * 24.f;
      float l1 = fmaxf(0.f, 1.6f - fabsf(r - (mid + amp * sinf(ph)))), l2 = fmaxf(0.f, 1.6f - fabsf(r - (mid - amp * sinf(ph))));
      float rim = fmaxf(fmaxf(0.f, 1.8f - fabsf(r - RG_B0)), fmaxf(0.f, 1.8f - fabsf(r - RG_B1)));
      mixc(rr, gg, bb, theme::SILVER_LO, fminf(l2, 1.f)); mixc(rr, gg, bb, theme::SILVER, fminf(l1, 1.f)); mixc(rr, gg, bb, theme::SILVER_HI, fminf(rim, 1.f));
      float gl = ang > 180.f ? hpGlow : manaGlow;
      if (gl > 0.f) { mixc(rr, gg, bb, ang > 180.f ? g_gL : g_gR, gl * 0.6f); }
      a = fmaxf(a, fminf(fmaxf(fmaxf(l1, l2), rim), 1.f)) * cv;
      put(a, rr, gg, bb); continue;
    }
    {   // losanges argent dans les interstices haut et bas, entre l'anneau et la bordure
      float rm = (RG_OUT + RG_IN) * 0.5f, dx = x + 0.5f - RG_C, dy = y + 0.5f - RG_C;
      for (int sgn = -1; sgn <= 1; sgn += 2) {
        float cy = sgn * rm, d = fabsf(dx) * 1.6f + fabsf(dy - cy);   // losange allonge vertical
        if (d < 26.f) { float rr = theme::SILVER[0], gg = theme::SILVER[1], bb = theme::SILVER[2];
          if (d > 21.f) { rr = theme::SILVER_LO[0]; gg = theme::SILVER_LO[1]; bb = theme::SILVER_LO[2]; }
          else if (d < 8.f) { rr = theme::SILVER_HI[0]; gg = theme::SILVER_HI[1]; bb = theme::SILVER_HI[2]; }
          put(fminf(26.f - d, 1.f) * 0.97f, rr, gg, bb); goto next_px; }
      }
    }
    if (fabsf(r - RG_IL) < 2.2f) {   // filet argent interieur
      float k = fminf(2.2f - fabsf(r - RG_IL), 1.f); put(0.9f * k, theme::SILVER[0], theme::SILVER[1], theme::SILVER[2]); continue;
    }
    {
    float cov = fminf(fminf(RG_OUT - r + 0.5f, r - RG_IN + 0.5f), 1.f);   // couverture (bords lisses)
    if (cov <= 0.f) {   // hors de l'anneau : aura lumineuse autour de la partie restante en alerte (PV rouge, mana bleu)
      float dist = r > RG_OUT ? r - RG_OUT : RG_IN - r; const float AU = 22.f;
      bool lft = ang > 180.f; float gl = lft ? (ang <= hpEnd ? hpGlow : 0.f) : (ang >= mnEnd ? manaGlow : 0.f);
      if (gl > 0.f && dist < AU && (ang > RG_GAP && ang < 360.f - RG_GAP) && fabsf(ang - 180.f) > RG_GAP) {
        float k = (1.f - dist / AU); float a = k * k * gl * 0.9f;
        float cr = lft ? g_gL[0] : g_gR[0], cg = lft ? g_gL[1] : g_gR[1], cb = lft ? g_gL[2] : g_gR[2];
        px[y * WR_W + x] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(cr * a) << 16) | ((UINT32)(cg * a) << 8) | (UINT32)(cb * a);
      } else px[y * WR_W + x] = 0;
      continue;
    }
    float rr, gg, bb;
    bool left = ang > 180.f;
    float gapCov = fminf(fabsf(ang - 180.f), fminf(ang, 360.f - ang)) * (3.14159265f / 180.f) * r - RG_GAP * (3.14159265f / 180.f) * r;
    if (left) { bool full = ang <= hpEnd; const BYTE* c = full ? g_pL : g_pLd; rr = c[0]; gg = c[1]; bb = c[2];
                if (full && hpGlow > 0.f) { rr += (g_tL[0] - rr) * hpGlow; gg += (g_tL[1] - gg) * hpGlow; bb += (g_tL[2] - bb) * hpGlow; } }   // PV bas : rouge lumineux (presque blanc au pic)
    else      { bool full = ang >= mnEnd; const BYTE* c = full ? g_pR : g_pRd; rr = c[0]; gg = c[1]; bb = c[2];
                if (full && manaGlow > 0.f) { rr += (g_tR[0] - rr) * manaGlow; gg += (g_tR[1] - gg) * manaGlow; bb += (g_tR[2] - bb) * manaGlow; } }   // mana basse : bleu lumineux
    float edgeIn = r - RG_IN;                                        // lueur du cote de la partie restante
    (void)edgeIn;
    float edge = fminf(RG_OUT - r, r - RG_IN);                       // liseres argent (metal de l'inventaire) + filet sombre grave
    if (edge < 3.5f) { float k = fminf((3.5f - edge) / 2.f, 1.f); rr += (theme::SILVER[0] - rr) * k; gg += (theme::SILVER[1] - gg) * k; bb += (theme::SILVER[2] - bb) * k; }
    else if (edge < 5.f) { rr *= 0.45f; gg *= 0.45f; bb *= 0.45f; }
    float a = clamp01(cov) * clamp01(gapCov + 0.5f) * 0.95f;         // interstices transparents en haut et en bas
    px[y * WR_W + x] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(rr * a) << 16) | ((UINT32)(gg * a) << 8) | (UINT32)(bb * a);
    }
    next_px:;
  }
  // texte : contour noir puis lettres claires, dessines en masques (R = contour, G = lettres)
  static char lastTxt[64] = { 1 }; char curTxt[64]; sprintf_s(curTxt, "%s|%s", hpTxt, manaTxt);
  if (strcmp(curTxt, lastTxt)) {   // le texte (GDI, lent) n'est redessine que s'il change ; la pulsation reutilise le masque
  strcpy_s(lastTxt, curTxt);
  memset(mask, 0, WR_W * WR_H * 4);
  SetGraphicsMode(dc, GM_ADVANCED); SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_CENTER | TA_BASELINE);
  const float rMid = (RG_OUT + RG_IN) * 0.5f; const int th = 50;
  SetTextColor(dc, RGB(255, 0, 0));
  for (int oy = -3; oy <= 3; oy += 3) for (int ox = -3; ox <= 3; ox += 3) {
    if (!ox && !oy) continue;
    SetViewportOrgEx(dc, ox, oy, nullptr); ArcText(dc, hpTxt, 270.f, rMid, th); ArcText(dc, manaTxt, 90.f, rMid, th);
  }
  SetViewportOrgEx(dc, 0, 0, nullptr);
  SetTextColor(dc, RGB(0, 255, 0)); ArcText(dc, hpTxt, 270.f, rMid, th); ArcText(dc, manaTxt, 90.f, rMid, th);
  GdiFlush();
  }
  for (UINT i = 0; i < WR_W * WR_H; ++i) {
    UINT32 m = mask[i]; if (!(m & 0x00FFFF00u) && !(m & 0x00FF0000u)) continue;
    float o = ((m >> 16) & 255) / 255.f, l = ((m >> 8) & 255) / 255.f;
    UINT32 p = px[i];
    float a = (p >> 24) / 255.f, rr = ((p >> 16) & 255) / 255.f, gg = ((p >> 8) & 255) / 255.f, bb = (p & 255) / 255.f;   // pre-multiplie
    rr *= 1.f - o; gg *= 1.f - o; bb *= 1.f - o; a = a + (1.f - a) * o;                  // contour noir
    rr += (0.93f - rr) * l; gg += (0.935f - gg) * l; bb += (0.945f - bb) * l; a = a + (1.f - a) * l;   // lettres argent clair
    px[i] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(rr * 255.f) << 16) | ((UINT32)(gg * 255.f) << 8) | (UINT32)(bb * 255.f);
  }
}
// Emblem en entete des menus (menu de demarrage hors partie, menu pause) : petit quad dans le bandeau haut de la surface du menu.
static Sc g_scEmb; static XrCompositionLayerQuad g_embQ; static bool g_embFilled = false;
static uint32_t AddMenuEmblem(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (Xr_StereoActive() && !g_frozenMenu) return n;
  if (Ui_Suppressed() || !Logo_Pixels()) return n;
  Plane p; if (!CurrentPlane(&p)) return n;
  if (!g_scEmb.h && !EnsureSc(g_scEmb, LOGO_S, LOGO_S, "emblem menu")) return n;
  if (!g_embFilled) {
    static UINT32 px[LOGO_S * LOGO_S]; Logo_Faded(1.f, px);
    if (!FillSc(ctx, g_scEmb, px, LOGO_S)) return n;
    g_embFilled = true;
  }
  const float s = 0.55f;                                   // cote de l'emblem (m)
  V3 front = p.cyl ? Add3(p.c, p.n, -p.R) : p.c;           // point du menu au centre de la surface
  V3 pos = Add3(Add3(front, p.y, p.H * 0.5f - s * 0.5f - 0.12f), p.n, 0.01f);
  float qq[4]; QuatFromBasis(p.x, p.y, p.n, qq);
  XrCompositionLayerQuad& q = g_embQ; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.space = g_space; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  q.subImage.swapchain = g_scEmb.h; q.subImage.imageRect = { {0, 0}, {(int32_t)LOGO_S, (int32_t)LOGO_S} };
  q.pose.orientation = { qq[0], qq[1], qq[2], qq[3] }; q.pose.position = { pos.x, pos.y, pos.z }; q.size = { s, s };
  layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  return n;
}
static uint32_t AddWristLayer(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (!g_wristShow || g_wristOff || g_pointing || !g_gripSp[0]) return n;
  if (!g_scWrist.h && !EnsureSc(g_scWrist, WR_W, WR_H, "jauges main gauche")) return n;
  static HDC dc = nullptr; static HBITMAP bmp = nullptr; static void* bits = nullptr; static UINT32* px = nullptr;
  if (!dc) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = WR_W; bi.bmiHeader.biHeight = -(LONG)WR_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr); bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); SelectObject(dc, bmp);
    px = new UINT32[WR_W * WR_H];
  }
  static int last[6] = { -1, -1, -1, -1, -1, -1 }; static DWORD lastDraw = 0;
  int cur[6] = { (int)ceilf(g_wHp), (int)g_wMaxHp, (int)ceilf(g_wMana), (int)g_wMaxMana, (int)(g_wHpGlow * 12.f + 0.5f), (int)(g_wManaGlow * 12.f + 0.5f) };
  bool onlyGlow = !memcmp(cur, last, sizeof(int) * 4);
  if (bits && px && memcmp(cur, last, sizeof cur) && (!onlyGlow || GetTickCount() - lastDraw >= 40)) {   // pulsation : 25 images/s au plus
    lastDraw = GetTickCount();
    memcpy(last, cur, sizeof cur);
    char th[32], tm[32];
    if (g_wMaxHp < 0) strcpy_s(th, "?"); else sprintf_s(th, "%d / %d", cur[0] < 0 ? 0 : cur[0], cur[1]);
    if (g_wMaxMana < 0) strcpy_s(tm, "?"); else sprintf_s(tm, "%d / %d", cur[2] < 0 ? 0 : cur[2], cur[3]);
    DrawRing(px, dc, (UINT32*)bits, g_wMaxHp > 0 ? g_wHp / g_wMaxHp : 0.f, g_wMaxMana > 0 ? g_wMana / g_wMaxMana : 0.f, th, tm, cur[4] / 12.f, cur[5] / 12.f);
    uint32_t idx = 0;
    if (XR_SUCCEEDED(AcquireImage(g_scWrist, &idx))) {
      XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
      bool ok = XR_SUCCEEDED(xrWaitSwapchainImage(g_scWrist.h, &wi));
      if (ok) ctx->UpdateSubresource(g_scWrist.img[idx].texture, 0, nullptr, px, WR_W * 4, 0);
      if (XR_SUCCEEDED(xrReleaseSwapchainImage(g_scWrist.h, nullptr)) && ok) g_wristReady = true;
    }
  }
  // orientation : R = Rz * Ry * Rx (degres, axes de la manette : X droite, Y haut, Z vers l'arriere)
  const float k = 3.14159265f / 360.f;
  float qx[4] = { sinf(g_wRot[0] * k), 0, 0, cosf(g_wRot[0] * k) }, qy[4] = { 0, sinf(g_wRot[1] * k), 0, cosf(g_wRot[1] * k) },
        qz[4] = { 0, 0, sinf(g_wRot[2] * k), cosf(g_wRot[2] * k) }, t1[4], q[4];
  QMul(qy, qx, t1); QMul(qz, t1, q);
  if (!g_wristReady) return n;   // aucune image encore liberee : couche invalide
  // Couche exprimee directement dans l'espace de la manette gauche (grip) : le compositeur la replace a chaque
  // rafraichissement du casque, meme quand le jeu rend moins vite -> plus de retard derriere la main.
  XrCompositionLayerQuad& L = g_wristQ; L = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  L.space = g_gripSp[0]; L.eyeVisibility = XR_EYE_VISIBILITY_BOTH; L.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  L.subImage.swapchain = g_scWrist.h; L.subImage.imageRect = { {0, 0}, {(int32_t)WR_W, (int32_t)WR_H} };
  L.pose.orientation = { q[0], q[1], q[2], q[3] };
  L.pose.position = { g_wPos[0], g_wPos[1], g_wPos[2] };
  if (g_wShield && g_in.gripValid[0]) {   // bouclier : le dos de la main est contre le bois -> jauges devant le poing, tournees vers la tete
    const float* gq = g_in.gripQuat[0]; const float* gp = g_in.gripPos[0];
    V3 z{ g_headPos[0] - gp[0], g_headPos[1] - gp[1], g_headPos[2] - gp[2] };
    float l = sqrtf(z.x*z.x + z.y*z.y + z.z*z.z);
    if (l > 0.10f) {
      z.x /= l; z.y /= l; z.z /= l;
      V3 x{ z.z, 0.f, -z.x }; float lx = sqrtf(x.x*x.x + x.z*x.z);   // X = haut du monde x Z
      if (lx > 1e-3f) {
        x.x /= lx; x.z /= lx;
        V3 y{ z.y*x.z - z.z*x.y, z.z*x.x - z.x*x.z, z.x*x.y - z.y*x.x };
        float qw[4], qi[4] = { -gq[0], -gq[1], -gq[2], gq[3] }, ql[4];
        QuatFromBasis(x, y, z, qw); QMul(qi, qw, ql);   // orientation exprimee dans le repere de la manette
        float d[4] = { z.x * 0.07f, z.y * 0.07f, z.z * 0.07f, 0.f }, t2[4], dl[4];   // 7 cm du poing vers la tete
        QMul(qi, d, t2); QMul(t2, gq, dl);
        L.pose.orientation = { ql[0], ql[1], ql[2], ql[3] };
        L.pose.position = { dl[0], dl[1], dl[2] };
      }
    }
  }
  L.size = { g_wWidth, g_wWidth * (float)WR_H / (float)WR_W };
  { static bool once = false; if (!once) { once = true; Log("OpenXR: jauges PV/mana affichees sur la main gauche"); } }
  layers[n++] = (const XrCompositionLayerBaseHeader*)&L;
  g_wristInFrame = true;
  return n;
}

// ---- Vignette de confort : quad fixe devant le visage, noir sur les bords ; l'ouverture se referme quand on se deplace / tourne ----
static const UINT VG_S = 256;
static Sc g_scVig; static XrCompositionLayerQuad g_vigQ;
static bool g_vigOn = false; static float g_vigStr = 0.8f, g_vigClose = 0.7f, g_vigAct = 0.f, g_vigCur = 0.f;
static int g_vigDrawn = -1;   // niveau deja dessine (-1 : a redessiner)
void Xr_SetVignette(bool on, float strength, float closing) { g_vigDrawn = -1; g_vigOn = on; g_vigStr = strength < 0.f ? 0.f : (strength > 1.f ? 1.f : strength); g_vigClose = closing < 0.f ? 0.f : (closing > 1.f ? 1.f : closing); }
void Xr_SetComfortActivity(float a) { g_vigAct = a < 0.f ? 0.f : (a > 1.f ? 1.f : a); }
static uint32_t AddVignette(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  static DWORD last = 0; DWORD now = GetTickCount(); float dt = last ? (now - last) * 0.001f : 0.f; last = now; if (dt > 0.1f) dt = 0.1f;
  float target = g_vigOn && !g_pointing ? g_vigAct : 0.f;
  float rate = target > g_vigCur ? 6.f : 2.f;                       // se ferme vite, se rouvre doucement
  g_vigCur += (target - g_vigCur) * fminf(1.f, rate * dt);
  if (g_vigCur < 0.01f) { g_vigCur = 0.f; return n; }
  if (!g_scVig.h && !EnsureSc(g_scVig, VG_S, VG_S, "vignette")) return n;
  int lvl = (int)(g_vigCur * 32.f + 0.5f);
  if (lvl != g_vigDrawn) {
    static UINT32 px[VG_S * VG_S];
    // Rayon de la zone claire en degres depuis le centre du regard. Le Quest 3 ne montre qu'un peu plus de 50 deg : ouverte = 62 deg
    // (rien de visible), fermee a fond = 48 - 22 x fermeture (35 deg au reglage 0,6), puis fondu au noir sur 14 deg.
    const float ac = 62.f + ((48.f - 22.f * g_vigClose) - 62.f) * ((float)lvl / 32.f);
    for (UINT y = 0; y < VG_S; ++y) for (UINT x = 0; x < VG_S; ++x) {
      float dx = ((x + 0.5f) / VG_S - 0.5f) * 2.f, dy = ((y + 0.5f) / VG_S - 0.5f) * 2.f, r = sqrtf(dx * dx + dy * dy);
      const float ang = atanf(r * 3.f) * 57.29578f;   // quad de 3 m a 0,5 m : bord = 3 en tangente
      float t = (ang - ac) / 14.f; t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t); t = t * t * (3.f - 2.f * t);
      px[y * VG_S + x] = ((UINT32)(t * g_vigStr * 255.f + 0.5f)) << 24;   // noir pre-multiplie
    }
    if (!FillSc(ctx, g_scVig, px, VG_S)) return n;
    g_vigDrawn = lvl;
  }
  XrCompositionLayerQuad& q = g_vigQ; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.space = g_viewSpace; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  q.subImage.swapchain = g_scVig.h; q.subImage.imageRect = { {0, 0}, {(int32_t)VG_S, (int32_t)VG_S} };
  q.pose.orientation = { 0.f, 0.f, 0.f, 1.f }; q.pose.position = { 0.f, 0.f, -0.5f }; q.size = { 3.0f, 3.0f };
  layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  return n;
}
// ---- Compteur de FPS : petit texte fixe en haut a droite du champ de vision (images soumises au casque par seconde) ----
static const UINT FP_W = 512, FP_H = 64;
static Sc g_scFps; static XrCompositionLayerQuad g_fpsQ; static bool g_fpsOn = false; static int g_fpsShown = -1;
void Xr_SetShowFps(bool on) { g_fpsOn = on; }
static int g_fpsNow = 0;
void Xr_GetFps(int* fps, int* w, int* h) { UINT gw = 0, gh = 0; Bridge_GetSize(&gw, &gh); *fps = g_fpsNow; *w = (int)gw; *h = (int)gh; }
static uint32_t AddFps(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  static DWORD t0 = 0; static int cnt = 0, fps = 0; DWORD now = GetTickCount(); ++cnt;
  if (!t0) t0 = now; else if (now - t0 >= 500) { fps = (int)(cnt * 1000.f / (now - t0) + 0.5f); cnt = 0; t0 = now; g_fpsNow = fps; }
  if (!g_fpsOn) { g_fpsShown = -1; return n; }
  if (!g_scFps.h && !EnsureSc(g_scFps, FP_W, FP_H, "fps")) return n;
  UINT gw = 0, gh = 0; Bridge_GetSize(&gw, &gh);   // taille reellement rendue par le jeu (celle de ce lancement)
  static UINT resShown = 0;
  if (fps != g_fpsShown || gh != resShown) {
    resShown = gh;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = FP_W; bi.bmiHeader.biHeight = -(LONG)FP_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { DeleteDC(dc); return n; }
    HGDIOBJ ob = SelectObject(dc, bmp); memset(bits, 0, FP_W * FP_H * 4);
    HFONT f = theme::MakeFont(44, true); HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_RIGHT | TA_TOP);
    char s[48]; int len = sprintf_s(s, "%d FPS  %ux%u", fps, gw, gh);
    SetTextColor(dc, RGB(255, 0, 0));
    for (int oy = -2; oy <= 2; oy += 2) for (int ox = -2; ox <= 2; ox += 2) if (ox || oy) TextOutA(dc, FP_W - 10 + ox, 8 + oy, s, len);
    SetTextColor(dc, RGB(0, 255, 0)); TextOutA(dc, FP_W - 10, 8, s, len);
    GdiFlush();
    static UINT32 px[FP_W * FP_H]; const UINT32* m = (const UINT32*)bits;
    for (UINT i = 0; i < FP_W * FP_H; ++i) {
      float o = ((m[i] >> 16) & 255) / 255.f, l = ((m[i] >> 8) & 255) / 255.f;
      float a = o + (1.f - o) * l, c = l * 0.35f + 0.55f * l * (fps >= 60 ? 0.f : 0.f);
      c = l; px[i] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(c * 255.f) << 16) | ((UINT32)(c * 255.f) << 8) | (UINT32)(c * 255.f);
    }
    SelectObject(dc, of); DeleteObject(f); SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
    if (!FillSc(ctx, g_scFps, px, FP_W)) return n;
    g_fpsShown = fps;
  }
  XrCompositionLayerQuad& q = g_fpsQ; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.space = g_viewSpace; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  q.subImage.swapchain = g_scFps.h; q.subImage.imageRect = { {0, 0}, {(int32_t)FP_W, (int32_t)FP_H} };
  q.pose.orientation = { 0.f, 0.f, 0.f, 1.f }; q.pose.position = { 0.12f, 0.17f, -0.7f }; q.size = { 0.32f, 0.04f };   // meme bord droit qu'avant, deux fois plus large
  layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  return n;
}
// ---- Jauge de charge de l'arc : barre verticale accrochee a la main de l'arc, le long du bois superieur (gris fume, argent tresse, bleu) ----
static const UINT BG_W = 64, BG_H = 256;
static Sc g_scBg; static XrCompositionLayerQuad g_bgQ; static bool g_bgOn = true; static float g_bgFrac = -1.f; static int g_bgShown = -1;
static float g_bfP[3], g_bfQ[4]; static DWORD g_bfTick = 0;
void Xr_SetBowFrame(const float pos[3], const float quat[4], const float cpos[3], const float cquat[4]) {   // repere de l arc (local manette) + pose de la manette au meme instant -> pose monde
  const float* u = cquat; float cx = u[1] * pos[2] - u[2] * pos[1], cy = u[2] * pos[0] - u[0] * pos[2], cz = u[0] * pos[1] - u[1] * pos[0];
  float dx = u[1] * cz - u[2] * cy, dy = u[2] * cx - u[0] * cz, dz = u[0] * cy - u[1] * cx;
  g_bfP[0] = cpos[0] + pos[0] + 2.f * (u[3] * cx + dx); g_bfP[1] = cpos[1] + pos[1] + 2.f * (u[3] * cy + dy); g_bfP[2] = cpos[2] + pos[2] + 2.f * (u[3] * cz + dz);
  QMul(cquat, quat, g_bfQ); g_bfTick = GetTickCount();
}
static float g_bgPos[3] = { 0.03f, 0.08f, 0.30f }, g_bgZ = 0.f, g_bgRot[3] = { 0.f, 0.f, 0.f };   // decalage lateral, hauteur du bas, longueur (m) ; profondeur ; rotation XYZ (deg)
void Xr_SetBowGaugeOn(bool on) { g_bgOn = on; }
void Xr_SetBowGauge(float frac) { g_bgFrac = frac; }
static bool g_bgFast = false;
void Xr_SetBowGaugeFast(bool fast) { g_bgFast = fast; }
void Xr_SetBowGaugePos(float xcm, float ycm, float lencm, float zcm, float rx, float ry, float rz) { g_bgPos[0] = xcm * 0.01f; g_bgPos[1] = ycm * 0.01f; g_bgPos[2] = lencm * 0.01f; g_bgZ = zcm * 0.01f; g_bgRot[0] = rx; g_bgRot[1] = ry; g_bgRot[2] = rz; }
// ---- Aide a l'ecran (bas a droite) : les commandes de ce qu'on tient, avec les icones des manettes ----
static const UINT WH_W = 700, WH_H = 264, WH_ROW = 66;
static Sc g_scHelp; static XrCompositionLayerQuad g_helpQ; static bool g_helpOn = true; static int g_helpKey = 0, g_helpDrawn = -1; static DWORD g_helpTick = 0;
void Xr_SetWeaponHelpOn(bool on) { g_helpOn = on; }
void Xr_SetWeaponHelp(int kind, bool gestures, bool heavy, bool parry) { g_helpKey = kind | (gestures ? 16 : 0) | (heavy ? 32 : 0) | (parry ? 64 : 0); g_helpTick = GetTickCount(); }

static Sc g_scSneak; static XrCompositionLayerQuad g_sneakQ; static float g_sneak = -1.f; static int g_sneakDrawn = -1;
void Xr_SetStealth(float v) { g_sneak = v; }
static uint32_t AddStealth(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (g_sneak < 0.f || g_pointing) return n;
  if (!g_scSneak.h && !EnsureSc(g_scSneak, stealth::S, stealth::S, "jauge furtivite")) return n;
  const int step = (int)(fminf(g_sneak, 1.f) * 48.f + 0.5f);
  if (step != g_sneakDrawn) {
    static UINT32 px[stealth::S * stealth::S]; stealth::Draw((unsigned*)px, step / 48.f);
    if (!FillSc(ctx, g_scSneak, px, stealth::S)) return n;
    g_sneakDrawn = step;
  }
  XrCompositionLayerQuad& q = g_sneakQ; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.space = g_viewSpace; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  q.subImage.swapchain = g_scSneak.h; q.subImage.imageRect = { {0, 0}, {stealth::S, stealth::S} };
  q.pose.orientation = { 0.f, 0.f, 0.f, 1.f }; q.pose.position = { 0.f, -0.12f, -1.0f }; q.size = { 0.07f, 0.07f };   // un peu sous le regard
  layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  return n;
}
static Sc g_scVit; static XrCompositionLayerQuad g_vitQ; static float g_vitS = -1.f, g_vitA = -1.f; static bool g_vitReady = false; static int g_vitDrawn = -1;
void Xr_SetVitals(float stam, float adr, bool ready) { g_vitS = stam; g_vitA = adr; g_vitReady = ready; }
static uint32_t AddVitals(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if ((g_vitS < 0.f && g_vitA < 0.f) || g_pointing) return n;
  if (!g_scVit.h && !EnsureSc(g_scVit, vitals::W, vitals::H, "endurance adrenaline")) return n;
  const int s = g_vitS < 0.f ? 0 : 1 + (int)(fminf(g_vitS, 1.f) * 64.f + 0.5f), a = g_vitA < 0.f ? 0 : 1 + (int)(fminf(g_vitA, 1.f) * 64.f + 0.5f);
  const int pulse = g_vitReady ? (int)((0.5f + 0.5f * sinf(GetTickCount() * 0.008f)) * 6.f + 0.5f) : 0;
  const int key = s | (a << 8) | (pulse << 16) | (g_vitReady ? 1 << 24 : 0);
  if (key != g_vitDrawn) {
    static UINT32 px[vitals::W * vitals::H]; vitals::Draw((unsigned*)px, g_vitS, g_vitA, g_vitReady, pulse / 6.f);
    if (!FillSc(ctx, g_scVit, px, vitals::W)) return n;
    g_vitDrawn = key;
  }
  XrCompositionLayerQuad& q = g_vitQ; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.space = g_viewSpace; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  q.subImage.swapchain = g_scVit.h; q.subImage.imageRect = { {0, 0}, {vitals::W, vitals::H} };
  q.pose.orientation = { 0.f, 0.f, 0.f, 1.f }; q.pose.position = { 0.f, -0.22f, -1.0f }; q.size = { 0.18f, 0.052f };   // sous la jauge de furtivite
  layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  return n;
}
static uint32_t AddWeaponHelp(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  const int kind = g_helpKey & 15;
  if (!g_helpOn || g_pointing || kind == WH_NONE || GetTickCount() - g_helpTick > 300) return n;
  if (!g_scHelp.h && !EnsureSc(g_scHelp, WH_W, WH_H, "aide commandes")) return n;
  if (g_helpKey != g_helpDrawn) {
    const bool gest = (g_helpKey & 16) != 0, heavy = (g_helpKey & 32) != 0, parry = (g_helpKey & 64) != 0;
    struct Line { const wchar_t* icon[2]; const wchar_t* note; const wchar_t* act; };   // icones, precision, action
    Line l[4]; int nl = 0;
    auto add = [&](const wchar_t* a, const wchar_t* b, const wchar_t* note, const wchar_t* act) { if (nl < 4) l[nl++] = { { a, b }, note, act }; };
    switch (kind) {
      case WH_MELEE: case WH_SHIELD: case WH_DAGGER:
        add(L"trigger_R", nullptr, L"", L"Attaque");
        if (gest) {
          if (kind == WH_DAGGER) add(L"grip_L", L"grip_R", L"+ geste", L"Attaque"); else add(L"grip_R", nullptr, L"+ geste", L"Attaque");
          if (heavy) add(L"grip_R", L"trigger_R", L"", L"Attaque lourde");
        }
        add(L"grip_L", nullptr, gest && parry ? (kind == WH_SHIELD ? L"ou bouclier levé" : L"ou arme en travers") : L"", L"Parade");
        break;
      case WH_BOW:   add(L"trigger_R", nullptr, L"maintenir, relâcher", L"Tirer"); add(L"trigger_L", nullptr, L"arc tendu", L"Loupe"); add(nullptr, nullptr, L"stick droit haut/bas", L"Zoom"); break;
      case WH_SPELL: add(L"trigger_R", nullptr, L"", L"Lancer le sort"); break;
      case WH_TK:    add(L"grip_R", nullptr, L"maintenir", L"Saisir"); add(L"trigger_L", nullptr, L"", L"Poser"); break;
      case WH_CARRY: add(L"trigger_R", nullptr, L"", L"Lancer"); add(L"grip_R", nullptr, L"", L"Poser"); break;
    }
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = WH_W; bi.bmiHeader.biHeight = -(LONG)WH_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { DeleteDC(dc); return n; }
    HGDIOBJ ob = SelectObject(dc, bmp); memset(bits, 0, WH_W * WH_H * 4);
    HFONT fa = theme::MakeFont(36, true), fn = theme::MakeFont(28, true); HGDIOBJ of = SelectObject(dc, fa);
    SetBkMode(dc, TRANSPARENT);
    auto text = [&](HFONT f, UINT align, int x, int y, const wchar_t* s) {   // contour (rouge = masque) puis lettres
      const int len = (int)wcslen(s); SelectObject(dc, f); SetTextAlign(dc, align | TA_TOP);
      SetTextColor(dc, RGB(255, 0, 0));
      for (int oy = -2; oy <= 2; oy += 2) for (int ox = -2; ox <= 2; ox += 2) if (ox || oy) TextOutW(dc, x + ox, y + oy, s, len);
      SetTextColor(dc, RGB(0, 255, 0)); TextOutW(dc, x, y, s, len);
    };
    const int KEYS_R = 350, ACT_X = 374, IC = 58;   // touches alignees a droite contre la colonne des actions ; lignes calees en bas
    struct Put { const wchar_t* name; int x, y; }; Put put[8]; int np = 0;
    for (int i = 0; i < nl; ++i) {
      const int y = (int)WH_H - (nl - i) * (int)WH_ROW;
      text(fa, TA_LEFT, ACT_X, y + 14, l[i].act);
      int x = KEYS_R;
      if (l[i].note[0]) { SIZE sz{}; SelectObject(dc, fn); GetTextExtentPoint32W(dc, l[i].note, (int)wcslen(l[i].note), &sz); text(fn, TA_RIGHT, x, y + 18, l[i].note); x -= sz.cx + 8; }
      for (int k = 1; k >= 0; --k) if (l[i].icon[k]) { x -= IC; put[np++] = { l[i].icon[k], x, y + 4 }; x -= 4; }
    }
    GdiFlush();
    static UINT32 px[WH_W * WH_H]; const UINT32* m = (const UINT32*)bits;
    for (UINT i = 0; i < WH_W * WH_H; ++i) {
      float o = ((m[i] >> 16) & 255) / 255.f, lum = ((m[i] >> 8) & 255) / 255.f;
      float a = o + (1.f - o) * lum, c = lum * 0.91f;   // argent clair, contour noir ; pre-multiplie
      px[i] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(c * 255.f) << 16) | ((UINT32)(c * 255.f) << 8) | (UINT32)(c * 255.f);
    }
    SelectObject(dc, of); DeleteObject(fa); DeleteObject(fn); SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
    for (int i = 0; i < np; ++i) Icons_Blend(px, WH_W, WH_H, put[i].x, put[i].y, IC, put[i].name);
    if (!FillSc(ctx, g_scHelp, px, WH_W)) return n;
    g_helpDrawn = g_helpKey;
  }
  XrCompositionLayerQuad& q = g_helpQ; q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  q.space = g_viewSpace; q.eyeVisibility = XR_EYE_VISIBILITY_BOTH; q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  q.subImage.swapchain = g_scHelp.h; q.subImage.imageRect = { {0, 0}, {(int32_t)WH_W, (int32_t)WH_H} };
  q.pose.orientation = { 0.f, 0.f, 0.f, 1.f }; q.pose.position = { 0.44f, -0.40f, -0.9f }; q.size = { 0.4375f, 0.165f };
  layers[n++] = (const XrCompositionLayerBaseHeader*)&q;
  return n;
}

// ---- Epee : barre de charge (attaque lourde) et lueur de parade, posees le long de la lame (repere de la manette droite) ----
static Sc g_scBl; static XrCompositionLayerQuad g_blQ[4]; static float g_bdP[3], g_bdQ[4], g_blThick = 0.03f, g_blWidth = 0.07f; static DWORD g_bdTick = 0;   // pose monde de l epee (repere : X largeur, Y vers la pointe, Z normale de la face)
void Xr_SetBladeFrame(const float pos[3], const float quat[4], const float cpos[3], const float cquat[4]) {
  const float* u = cquat; float cx = u[1] * pos[2] - u[2] * pos[1], cy = u[2] * pos[0] - u[0] * pos[2], cz = u[0] * pos[1] - u[1] * pos[0];
  float dx = u[1] * cz - u[2] * cy, dy = u[2] * cx - u[0] * cz, dz = u[0] * cy - u[1] * cx;
  g_bdP[0] = cpos[0] + pos[0] + 2.f * (u[3] * cx + dx); g_bdP[1] = cpos[1] + pos[1] + 2.f * (u[3] * cy + dy); g_bdP[2] = cpos[2] + pos[2] + 2.f * (u[3] * cz + dz);
  QMul(cquat, quat, g_bdQ); g_bdTick = GetTickCount();
} static bool g_blOn = true; static float g_blFrac = -1.f; static bool g_blParry = false; static int g_blShown = -1;
void Xr_SetBladeOn(bool on) { g_blOn = on; }
void Xr_SetBladeBar(float frac) { g_blFrac = frac; }
void Xr_SetBladeParry(bool on) { g_blParry = on; }
// ---- Jauge d'epee sur le dos de la main droite : meme anneau que les PV / mana (main gauche). Moitie gauche = charge de l'attaque lourde, moitie droite = parade ----
static Sc g_scSw; static XrCompositionLayerQuad g_swQ; static bool g_swReady = false;
static float g_sPos[3] = { 0.025f, -0.06f, -0.08f }, g_sWidth = 0.08f, g_sRot[3] = { 160.f, -90.f, 0.f };
void Xr_SetBladePos(float x, float y, float z, float rx, float ry, float rz, float widthCm) {
  g_sPos[0] = x * 0.01f; g_sPos[1] = y * 0.01f; g_sPos[2] = z * 0.01f; if (widthCm > 1.f) g_sWidth = widthCm * 0.01f; g_sRot[0] = rx; g_sRot[1] = ry; g_sRot[2] = rz; }
static void SetRingPalette(int mode) {   // 0 = PV / mana, 1 = charge (bleu), 2 = parade (acier)
  static const BYTE PARRY[3] = { 175, 215, 240 }, PARRY_D[3] = { 38, 48, 62 };
  if (mode == 1) { g_pL = g_pR = theme::MANA; g_pLd = g_pRd = theme::MANA_DARK;
    const BYTE gl[3] = { 90, 180, 255 }, tl[3] = { 170, 235, 255 }; memcpy(g_gL, gl, 3); memcpy(g_gR, gl, 3); memcpy(g_tL, tl, 3); memcpy(g_tR, tl, 3); }
  else if (mode == 2) { g_pL = theme::MANA; g_pLd = theme::MANA_DARK; g_pR = PARRY; g_pRd = PARRY_D;
    const BYTE gl[3] = { 90, 180, 255 }, gr[3] = { 200, 235, 255 }, tl[3] = { 170, 235, 255 }, tr[3] = { 255, 255, 255 };
    memcpy(g_gL, gl, 3); memcpy(g_gR, gr, 3); memcpy(g_tL, tl, 3); memcpy(g_tR, tr, 3); }
  else { g_pL = theme::HP; g_pLd = theme::HP_DARK; g_pR = theme::MANA; g_pRd = theme::MANA_DARK;
    const BYTE gl[3] = { 255, 60, 45 }, gr[3] = { 90, 180, 255 }, tl[3] = { 255, 150, 120 }, tr[3] = { 150, 220, 255 };
    memcpy(g_gL, gl, 3); memcpy(g_gR, gr, 3); memcpy(g_tL, tl, 3); memcpy(g_tR, tr, 3); }
}
static uint32_t AddBladeBar(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  const bool charge = g_blFrac >= 0.f;
  if (!g_blOn || (!charge && !g_blParry) || g_pointing || !g_gripSp[1]) { g_blShown = -1; return n; }
  if (!g_scSw.h && !EnsureSc(g_scSw, WR_W, WR_H, "jauge epee")) return n;
  static HDC dc = nullptr; static HBITMAP bmp = nullptr; static void* bits = nullptr; static UINT32* px = nullptr;
  if (!dc) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = WR_W; bi.bmiHeader.biHeight = -(LONG)WR_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr); bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); SelectObject(dc, bmp);
    px = new UINT32[WR_W * WR_H];
  }
  const float fr = charge ? (g_blFrac > 1.f ? 1.f : g_blFrac) : 0.f; const bool ready = charge && g_blFrac >= 1.f;
  const float pulse = 0.5f + 0.5f * sinf(GetTickCount() * 0.012f);
  const float gLeft = ready ? 0.45f + 0.55f * pulse : 0.f, gRight = g_blParry ? 0.4f + 0.6f * pulse : 0.f;
  static int last[4] = { -1, -1, -1, -1 };
  int cur[4] = { (int)(fr * 48.f + 0.5f), g_blParry ? 1 : 0, (int)(gLeft * 12.f + 0.5f), (int)(gRight * 12.f + 0.5f) };
  if (bits && px && memcmp(cur, last, sizeof cur)) {
    memcpy(last, cur, sizeof cur);
    SetRingPalette(2);
    DrawRing(px, dc, (UINT32*)bits, fr, g_blParry ? 1.f : 0.f, "CHARGE", "PARADE", cur[2] / 12.f, cur[3] / 12.f);   // moitie gauche : charge, moitie droite : parade
    SetRingPalette(0);
    uint32_t idx = 0;
    if (XR_SUCCEEDED(AcquireImage(g_scSw, &idx))) {
      XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
      bool ok = XR_SUCCEEDED(xrWaitSwapchainImage(g_scSw.h, &wi));
      if (ok) ctx->UpdateSubresource(g_scSw.img[idx].texture, 0, nullptr, px, WR_W * 4, 0);
      if (XR_SUCCEEDED(xrReleaseSwapchainImage(g_scSw.h, nullptr)) && ok) g_swReady = true;
    }
  }
  if (!g_swReady) return n;
  const float k = 3.14159265f / 360.f;
  float qx[4] = { sinf(g_sRot[0] * k), 0, 0, cosf(g_sRot[0] * k) }, qy[4] = { 0, sinf(g_sRot[1] * k), 0, cosf(g_sRot[1] * k) },
        qz[4] = { 0, 0, sinf(g_sRot[2] * k), cosf(g_sRot[2] * k) }, t1[4], q[4];
  QMul(qy, qx, t1); QMul(qz, t1, q);
  XrCompositionLayerQuad& L = g_swQ; L = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  L.space = g_gripSp[1]; L.eyeVisibility = XR_EYE_VISIBILITY_BOTH; L.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  L.subImage.swapchain = g_scSw.h; L.subImage.imageRect = { {0, 0}, {(int32_t)WR_W, (int32_t)WR_H} };
  L.pose.orientation = { q[0], q[1], q[2], q[3] }; L.pose.position = { g_sPos[0], g_sPos[1], g_sPos[2] };
  L.size = { g_sWidth, g_sWidth * (float)WR_H / (float)WR_W };
  layers[n++] = (const XrCompositionLayerBaseHeader*)&L;
  return n;
}
// ---- Libelle "Grip" au-dessus de la main droite quand le jeu designe un objet utilisable (remplace le cadre du HUD du jeu) ----
static const UINT TL_W = 512, TL_H = 192;
static Sc g_scTgt; static XrCompositionLayerQuad g_tgtQ; static int g_tgtDrawn = -1, g_gripState = 0;
void Xr_SetGripState(int s) { g_gripState = s < 0 || s > 4 ? 0 : s; }
static uint32_t AddTargetLabel(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (g_pointing) return n;
  float tcx = 0.f, tcy = 0.f, tw = 0.f, th = 0.f; const bool rect = View_AimTargetRect(&tcx, &tcy, &tw, &th);
  wchar_t name[48]; const int kind = View_UseTarget(name, 48);
  if (!rect && !kind) return n;
  int state = g_gripState;
  if (state == 4 && kind == 2) state = 1;   // on ne prend pas un PNJ par telekinesie : on lui parle de la main gauche
  if (!g_scTgt.h && !EnsureSc(g_scTgt, TL_W, TL_H, "libelle objet")) return n;
  static wchar_t drawnName[48] = L"";
  if (g_tgtDrawn != state || wcscmp(drawnName, name)) {
    // sans nom : « Grip » seul ; avec nom : le nom, puis l'action entre parentheses
    static const wchar_t* kAlone[5] = { L"Grip", L"Grip (gauche)", L"Grip (droite)", L"Aucune main libre", L"Télékinésie" };
    static const wchar_t* kUnder[5] = { L"(grip)", L"(grip gauche)", L"(grip droit)", L"(aucune main libre)", L"(Télékinésie)" };
    const bool named = name[0] != 0;
    const wchar_t* l1 = named ? name : kAlone[state]; const wchar_t* l2 = named ? kUnder[state] : L"";
    const int n1 = (int)wcslen(l1), n2 = (int)wcslen(l2), y1 = named ? 12 : 48, y2 = 86;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = TL_W; bi.bmiHeader.biHeight = -(LONG)TL_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { DeleteDC(dc); return n; }
    HGDIOBJ ob = SelectObject(dc, bmp);
    memset(bits, 0, TL_W * TL_H * 4);
    // La touche a presser est montree par son icone (grip gauche, droit, ou les deux) ; le texte reste pour les autres cas
    // et si les images manquent.
    static UINT32 probe[4];
    const bool icons = state <= 2 && Icons_Blend(probe, 2, 2, 0, 0, 112, L"grip_L") && Icons_Blend(probe, 2, 2, 0, 0, 112, L"grip_R");
    const int d1 = icons && !named ? 0 : n1, d2 = icons ? 0 : n2;
    HFONT f = theme::MakeFont(52, true); HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_CENTER | TA_TOP);
    SetTextColor(dc, RGB(255, 0, 0));   // contour (rouge = masque de contour)
    for (int oy = -3; oy <= 3; oy += 3) for (int ox = -3; ox <= 3; ox += 3) if (ox || oy) { TextOutW(dc, TL_W / 2 + ox, y1 + oy, l1, d1); TextOutW(dc, TL_W / 2 + ox, y2 + oy, l2, d2); }
    SetTextColor(dc, RGB(0, 255, 0)); TextOutW(dc, TL_W / 2, y1, l1, d1); TextOutW(dc, TL_W / 2, y2, l2, d2);
    GdiFlush();
    static UINT32 px[TL_W * TL_H]; const UINT32* m = (const UINT32*)bits;
    for (UINT i = 0; i < TL_W * TL_H; ++i) {
      float o = ((m[i] >> 16) & 255) / 255.f, l = ((m[i] >> 8) & 255) / 255.f;
      float a = o + (1.f - o) * l, c = l * 0.94f;   // lettres argent clair, contour noir ; pre-multiplie
      px[i] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(c * 255.f) << 16) | ((UINT32)(c * 255.f) << 8) | (UINT32)(c * 255.f);
    }
    SelectObject(dc, of); DeleteObject(f); SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
    if (icons) {
      const int sz = 112, gap = 12, iy = named ? 76 : 40, two = state == 0;
      const int x0 = (int)TL_W / 2 - (two ? sz + gap / 2 : sz / 2);
      if (state != 2) Icons_Blend(px, TL_W, TL_H, x0, iy, sz, L"grip_L");
      if (state != 1) Icons_Blend(px, TL_W, TL_H, two ? x0 + sz + gap : x0, iy, sz, L"grip_R");
    }
    if (!FillSc(ctx, g_scTgt, px, TL_W)) return n;
    g_tgtDrawn = state; wcscpy_s(drawnName, name);
  }
  // Libelle pose dans le monde, sur la direction de l'objet vu depuis la tete (le cadre du jeu donne sa position a l'ecran)
  if (!g_headValid) return n;
  const float hh = tanf(g_hmdHH > 0.1f ? g_hmdHH : 0.85f), hv = tanf(g_hmdHV > 0.1f ? g_hmdHV : 0.85f);
  const float asp = hh / hv;   // la vue 3D du jeu a l'aspect du champ de vision du casque
  if (!rect) { tcx = 0.5f * asp; tcy = 0.58f; tw = asp * 0.5f / (1.4f * 2.f * hh); }   // PNJ : un peu sous le centre du regard, a 1,4 m
  float lx = (tcx - 0.5f * asp) / (0.5f * asp) * hh, ly = -(tcy - 0.5f) * 2.f * hv, lz = -1.f;
  float len = sqrtf(lx * lx + ly * ly + 1.f); lx /= len; ly /= len; lz /= len;
  float wFrac = (tw > 0.02f ? tw : 0.02f) / asp;
  float dist = 0.5f / (wFrac * 2.f * hh); if (dist < 0.8f) dist = 0.8f; if (dist > 3.5f) dist = 3.5f;   // distance estimee d'apres la taille du cadre
  static float sd = 0.f; sd = sd > 0.f ? sd + (dist - sd) * 0.25f : dist;
  const float* q = g_headQuat; float vx = lx * sd, vy = ly * sd, vz = lz * sd;
  float cx = q[1] * vz - q[2] * vy, cy = q[2] * vx - q[0] * vz, cz = q[0] * vy - q[1] * vx;
  float dx = q[1] * cz - q[2] * cy, dy = q[2] * cx - q[0] * cz, dz = q[0] * cy - q[1] * cx;
  float rx = vx + 2.f * (q[3] * cx + dx), ry = vy + 2.f * (q[3] * cy + dy), rz = vz + 2.f * (q[3] * cz + dz);
  XrCompositionLayerQuad& L = g_tgtQ; L = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  L.space = g_space; L.eyeVisibility = XR_EYE_VISIBILITY_BOTH; L.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  L.subImage.swapchain = g_scTgt.h; L.subImage.imageRect = { {0, 0}, {(int32_t)TL_W, (int32_t)TL_H} };
  L.pose.orientation = { q[0], q[1], q[2], q[3] };
  L.pose.position = { g_headPos[0] + rx, g_headPos[1] + ry, g_headPos[2] + rz };
  const float sw = 0.28f * sd; L.size = { sw, sw * (float)TL_H / (float)TL_W };
  layers[n++] = (const XrCompositionLayerBaseHeader*)&L;
  return n;
}

// ---- Page de calibrage : par-dessus le menu de demarrage, fixe dans la piece, opaque, au-dessus de tout le reste ----
static Plane g_calPlane; static bool g_calPlaneOk = false;
static Sc g_scCal; static XrCompositionLayerQuad g_calQ; static UINT32* g_calPx = nullptr; static bool g_calFilled = false;
bool Xr_MenuPlaced() { return g_menuPlaced && !Xr_StereoActive(); }
bool Xr_CalibPointer(int hand, float* u, float* v) {
  V3 o, d; float t;
  if (!g_calPlaneOk || !RayPlane(hand, g_calPlane, u, v, &o, &d, &t)) return false;
  return *u >= 0.f && *u <= 1.f && *v >= 0.f && *v <= 1.f;
}
static uint32_t AddCalibLayer(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (!Ui_CalibActive()) { g_calFilled = false; g_calPlaneOk = false; return n; }
  Plane b; if (!CurrentPlane(&b)) return n;
  if (!g_scCal.h && !EnsureSc(g_scCal, CAL_W, CAL_H, "calibrage")) return n;
  if (!g_calPx) g_calPx = new UINT32[CAL_W * CAL_H];
  if (Ui_RenderCalib(g_calPx, b.H / b.W) || !g_calFilled) {
    g_calFilled = true;
    uint32_t idx = 0;
    if (XR_SUCCEEDED(AcquireImage(g_scCal, &idx))) {
      XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
      if (XR_SUCCEEDED(xrWaitSwapchainImage(g_scCal.h, &wi))) ctx->UpdateSubresource(g_scCal.img[idx].texture, 0, nullptr, g_calPx, CAL_W * 4, 0);
      xrReleaseSwapchainImage(g_scCal.h, nullptr);
    }
  }
  Plane p = b;   // plan plat a la place du menu, un peu devant, un peu plus grand
  if (b.cyl) p.c = Add3(b.c, b.n, -b.R);
  p.c = Add3(p.c, b.n, 0.04f); p.cyl = false; p.R = p.theta = 0.f; p.W = b.W * 1.04f; p.H = b.H * 1.04f;
  g_calPlane = p; g_calPlaneOk = true;
  XrCompositionLayerCylinderKHR dummy;
  layers[n++] = SurfaceLayer(p, g_calQ, dummy, g_scCal.h, (int)CAL_W, (int)CAL_H, 0);
  return n;
}

// ---- Roue de selection de la barre d'objets : 9 secteurs (case 1 en haut, sens horaire), fixee dans la piece a l'ouverture,
//      face au joueur, centree sur la main droite ; la direction de la main depuis le centre choisit le secteur. ----
static const UINT WL_N = 512;
static const float WL_DIAM = 0.30f, WL_DEAD = 0.035f;   // diametre (m) et zone morte au centre (m)
static Sc g_scWheel; static XrCompositionLayerQuad g_wheelQ;
static bool g_wheelOpen = false, g_wheelReady = false, g_wheelDirty = true;
static V3 g_wlC, g_wlX, g_wlY, g_wlN;
static int g_wheelSel = -1;
static BeltSlot g_wlItems[9];
void Xr_SetWheel(bool open, const BeltSlot* items) {
  if (items) { if (memcmp(items, g_wlItems, sizeof g_wlItems)) { memcpy(g_wlItems, items, sizeof g_wlItems); g_wheelDirty = true; } }
  if (open && !g_wheelOpen) {
    if (!g_in.valid || !g_in.poseValid[1] || !g_headValid) return;
    g_wlC = { g_in.pos[1][0], g_in.pos[1][1], g_in.pos[1][2] };
    V3 head = { g_headPos[0], g_headPos[1], g_headPos[2] };
    V3 n = { head.x - g_wlC.x, 0.f, head.z - g_wlC.z };                 // face a la tete, plan vertical
    n = Norm(n);
    g_wlN = n; g_wlY = { 0.f, 1.f, 0.f }; g_wlX = Norm(Cross(g_wlY, g_wlN));
    g_wheelSel = -1; g_wheelDirty = true; g_wheelReady = false;
    Log("OpenXR: roue de selection ouverte");
  }
  if (!open && g_wheelOpen) Log("OpenXR: roue de selection fermee (case %d)", g_wheelSel + 1);
  g_wheelOpen = open;
}
int Xr_WheelSel() { return g_wheelSel; }
static void WheelUpdateSel() {
  if (!g_in.valid || !g_in.poseValid[1]) return;
  V3 d = { g_in.pos[1][0] - g_wlC.x, g_in.pos[1][1] - g_wlC.y, g_in.pos[1][2] - g_wlC.z };
  float u = Dot(d, g_wlX), v = Dot(d, g_wlY);
  int sel = -1;
  if (u * u + v * v > WL_DEAD * WL_DEAD) {
    float ang = atan2f(u, v) * 57.29578f; if (ang < 0.f) ang += 360.f;   // 0 = haut, sens horaire
    sel = (int)((ang + 20.f) / 40.f) % 9;
  }
  if (sel != g_wheelSel) { g_wheelSel = sel; g_wheelDirty = true; }
}
// Melange le masque de texte (R = contour noir, G = lettres) sur l'image pre-multipliee.
static void ApplyTextMask(UINT32* px, const UINT32* mask, UINT count, float lr, float lg, float lb) {
  for (UINT i = 0; i < count; ++i) {
    UINT32 m = mask[i]; if (!(m & 0x00FFFF00u)) continue;
    float o = ((m >> 16) & 255) / 255.f, l = ((m >> 8) & 255) / 255.f;
    UINT32 p = px[i];
    float a = (p >> 24) / 255.f, rr = ((p >> 16) & 255) / 255.f, gg = ((p >> 8) & 255) / 255.f, bb = (p & 255) / 255.f;
    rr *= 1.f - o; gg *= 1.f - o; bb *= 1.f - o; a = a + (1.f - a) * o;
    rr += (lr - rr) * l; gg += (lg - gg) * l; bb += (lb - bb) * l; a = a + (1.f - a) * l;
    px[i] = ((UINT32)(a * 255.f) << 24) | ((UINT32)(rr * 255.f) << 16) | ((UINT32)(gg * 255.f) << 8) | (UINT32)(bb * 255.f);
  }
}
// Le dessin (512 x 512) se fait sur un fil a part, a partir d'une copie de l'etat : sur le fil du jeu il bloquait l'image a
// chaque case survolee. g_drState : 0 libre, 1 dessin en cours, 2 image prete a envoyer au casque.
static int g_drSel = -1; static BeltSlot g_drItems[9]; static UINT32 g_drIcon[9][BELT_ICON_W * BELT_ICON_H]; static bool g_drHas[9];
static std::atomic<int> g_drState{0}; static HANDLE g_drGo = nullptr;
static HDC g_drDc = nullptr; static void* g_drBits = nullptr; static UINT32* g_drPx = nullptr;
static void DrawWheel(UINT32* px, HDC dc, UINT32* mask) {
  // style de l'inventaire : cases gris fumee, liseres argent, case visee taupe, objet actif cercle de cyan, bordure tressee
  const float C = WL_N * 0.5f, RB1 = C - 4.f, RB0 = RB1 - 20.f, RO = RB0 - 4.f, RI = C * 0.36f, d2r = 3.14159265f / 180.f;
  auto mix = [](float& r, float& g, float& b, const BYTE* c, float t) { r += (c[0] - r) * t; g += (c[1] - g) * t; b += (c[2] - b) * t; };
  auto pack = [](float r, float g, float b, float a) {
    return ((UINT32)(a * 255.f) << 24) | ((UINT32)(r * a) << 16) | ((UINT32)(g * a) << 8) | (UINT32)(b * a); };
  // La geometrie (angles, distances) ne change jamais : calculee une seule fois. Refaite a chaque case survolee, elle bloquait
  // le jeu. Ensuite on ne recolorie que les pixels des cases.
  struct Cell { UINT32 i; float cov, edge; int k; };
  static std::vector<Cell> cells; static std::vector<UINT32> base;
  static std::vector<BYTE> zone, room;   // pour chaque pixel : case (1..9, 0 = hors case) et marge jusqu'au bord de la case
  if (base.empty()) {
    base.assign(WL_N * WL_N, 0u); zone.assign(WL_N * WL_N, 0); room.assign(WL_N * WL_N, 0);
    for (UINT y = 0; y < WL_N; ++y) for (UINT x = 0; x < WL_N; ++x) {
      float dx = x + 0.5f - C, dy = y + 0.5f - C, r = sqrtf(dx * dx + dy * dy);
      float ang = atan2f(dx, -dy) / d2r; if (ang < 0.f) ang += 360.f;
      float rr, gg, bb, a;
      if (r >= RB0 - 1.f) {   // bordure tressee : deux filets argent + deux brins sinusoidaux croises
        float cov = fminf(RB1 + 1.f - r, 1.f); if (cov <= 0.f) continue;
        rr = theme::CELL[0]; gg = theme::CELL[1]; bb = theme::CELL[2]; a = 0.7f;
        float mid = (RB0 + RB1) * 0.5f, amp = (RB1 - RB0) * 0.5f - 3.f;
        float s1 = mid + amp * sinf(ang * d2r * 36.f), s2 = mid - amp * sinf(ang * d2r * 36.f);
        float l1 = fmaxf(0.f, 1.6f - fabsf(r - s1)), l2 = fmaxf(0.f, 1.6f - fabsf(r - s2));
        float rim = fmaxf(fmaxf(0.f, 1.8f - fabsf(r - RB0)), fmaxf(0.f, 1.8f - fabsf(r - RB1)));
        mix(rr, gg, bb, theme::SILVER_LO, fminf(l2, 1.f)); mix(rr, gg, bb, theme::SILVER, fminf(l1, 1.f)); mix(rr, gg, bb, theme::SILVER_HI, fminf(rim, 1.f));
        a = fmaxf(a, fminf(fmaxf(fmaxf(l1, l2), rim), 1.f)); a *= cov;
      } else if (r < RI - 6.f) {   // disque central, cercle argent
        float cov = fminf(RI - 6.f - r, 1.f); rr = theme::CELL[0]; gg = theme::CELL[1]; bb = theme::CELL[2]; a = 0.78f;
        float e = RI - 6.f - r; if (e < 3.f) { mix(rr, gg, bb, theme::SILVER, (3.f - e) / 3.f); a = 0.95f; }
        a *= cov;
      } else {
        float cov = fminf(fminf(RO - r + 0.5f, r - RI + 0.5f), 1.f);
        if (cov <= 0.f) continue;
        float rel = fabsf(fmodf(ang + 20.f, 40.f) - 20.f);           // distance angulaire au centre du secteur
        float sep = (20.f - rel) * d2r * r;                           // distance (px) au bord du secteur
        cov *= fminf(fmaxf(sep - 2.f, 0.f), 1.f);                     // separations transparentes
        if (cov > 0.f) {
          const float edge = fminf(fminf(RO - r, r - RI), sep); const int k = (int)((ang + 20.f) / 40.f) % 9;
          cells.push_back({ y * WL_N + x, cov, edge, k });
          zone[y * WL_N + x] = (BYTE)(k + 1); room[y * WL_N + x] = (BYTE)fminf(fmaxf(edge, 0.f), 255.f);
        }
        continue;
      }
      if (a > 0.f) base[y * WL_N + x] = pack(rr, gg, bb, a);
    }
  }
  memcpy(px, base.data(), WL_N * WL_N * 4);
  for (const Cell& c : cells) {
    const int k = c.k;
    const bool sel = k == g_drSel, used = g_drItems[k].used, act = used && g_drItems[k].active;
    const BYTE* f = sel ? theme::SELECT : (used ? theme::CELL_USED : theme::CELL);
    float rr = f[0], gg = f[1], bb = f[2];
    const float a = (sel ? 0.93f : (used ? 0.86f : 0.6f)) * c.cov;
    const float rim = act ? 6.f : (sel ? 4.f : 2.5f);                // lisere : plus epais (cyan) autour de l'objet actif
    if (c.edge < rim) mix(rr, gg, bb, act ? theme::CYAN_HI : (sel ? theme::SILVER_HI : theme::SILVER), fminf((rim - c.edge) / 2.f, 1.f));
    else if (c.edge < rim + 1.5f) { rr *= 0.5f; gg *= 0.5f; bb *= 0.5f; }   // filet sombre grave sous le lisere
    px[c.i] = pack(rr, gg, bb, a);
  }
  // icones des objets (decoupees dans la barre du HUD), eclaircies : la barre du jeu est souvent estompee
  static UINT32 icon[BELT_ICON_W * BELT_ICON_H];
  // Une image ne sort jamais de sa case (le lisere reste visible) ni, au centre, du disque central.
  auto inside = [&](int k, bool centre, int X, int Y) {
    if (centre) { const float dx = X + 0.5f - C, dy = Y + 0.5f - C; return fminf(fmaxf(RI - 11.f - sqrtf(dx * dx + dy * dy), 0.f), 1.f); }
    const int i = Y * WL_N + X;
    return zone[i] != k + 1 ? 0.f : fminf(fmaxf((float)room[i] - 6.f, 0.f), 1.f);
  };
  auto blit = [&](int k, float cx, float cy, float scale, bool centre) {
    const UINT32* art = nullptr; int aw = 0, ah = 0;
    if (ItemIcon_Get(g_drItems[k].model, &art, &aw, &ah)) {   // image d'origine du jeu, avec sa transparence
      const float s = scale * BELT_ICON_W * 0.95f / aw;
      const int W = (int)(aw * s), H = (int)(ah * s), X0 = (int)(cx - W * 0.5f), Y0 = (int)(cy - H * 0.5f);
      for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const int X = X0 + x, Y = Y0 + y; if (X < 0 || Y < 0 || X >= (int)WL_N || Y >= (int)WL_N) continue;
        const float fx = (x + 0.5f) / s - 0.5f, fy = (y + 0.5f) / s - 0.5f;   // bilineaire, pixels pre-multiplies
        const int ix = (int)floorf(fx), iy = (int)floorf(fy); const float tx = fx - ix, ty = fy - iy;
        float c[4] = {};
        for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
          int sx = ix + i, sy = iy + j; sx = sx < 0 ? 0 : (sx >= aw ? aw - 1 : sx); sy = sy < 0 ? 0 : (sy >= ah ? ah - 1 : sy);
          const UINT32 v = art[sy * aw + sx]; const float wgt = (i ? tx : 1.f - tx) * (j ? ty : 1.f - ty);
          for (int q = 0; q < 4; ++q) c[q] += ((v >> (8 * q)) & 255) * wgt;
        }
        const float m = inside(k, centre, X, Y); for (float& cc : c) cc *= m;
        if (c[3] <= 0.5f) continue;
        const UINT32 p = px[Y * WL_N + X]; const float keep = 1.f - c[3] / 255.f;
        UINT32 o = 0; for (int q = 0; q < 4; ++q) o |= (UINT32)fminf(((p >> (8 * q)) & 255) * keep + c[q], 255.f) << (8 * q);
        px[Y * WL_N + X] = o;
      }
      return true;
    }
    if (!g_drHas[k]) return false;   // objet sans image connue (sort...) : decoupe dans la barre du HUD
    memcpy(icon, g_drIcon[k], sizeof icon);
    unsigned mx = 0;
    for (UINT32 v : icon) { unsigned m = v & 255; if (((v >> 8) & 255) > m) m = (v >> 8) & 255; if (((v >> 16) & 255) > m) m = (v >> 16) & 255; if (m > mx) mx = m; }
    float gain = mx > 8 ? fminf(235.f / mx, 5.f) : 1.f;
    int W = (int)(BELT_ICON_W * scale), H = (int)(BELT_ICON_H * scale), X0 = (int)(cx - W * 0.5f), Y0 = (int)(cy - H * 0.5f);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
      int X = X0 + x, Y = Y0 + y; if (X < 0 || Y < 0 || X >= (int)WL_N || Y >= (int)WL_N) continue;
      float fx = (x + 0.5f) / scale - 0.5f, fy = (y + 0.5f) / scale - 0.5f;       // echantillonnage bilineaire
      int ix = (int)floorf(fx), iy = (int)floorf(fy); float tx = fx - ix, ty = fy - iy;
      float c[3] = {};
      for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
        int sx = ix + i, sy = iy + j; sx = sx < 0 ? 0 : (sx >= BELT_ICON_W ? BELT_ICON_W - 1 : sx); sy = sy < 0 ? 0 : (sy >= BELT_ICON_H ? BELT_ICON_H - 1 : sy);
        UINT32 v = icon[sy * BELT_ICON_W + sx]; float wgt = (i ? tx : 1.f - tx) * (j ? ty : 1.f - ty);
        c[0] += (v & 255) * wgt; c[1] += ((v >> 8) & 255) * wgt; c[2] += ((v >> 16) & 255) * wgt;
      }
      for (float& cc : c) cc = fminf(cc * gain, 255.f);
      float ia = fminf(fmaxf(fmaxf(c[0], c[1]), c[2]) / 255.f * 1.4f, 1.f);       // alpha deduit de la luminosite (fond noir)
      const float m = inside(k, centre, X, Y); ia *= m; for (float& cc : c) cc *= m;
      if (ia <= 0.01f) continue;
      UINT32 p = px[Y * WL_N + X]; float a = (p >> 24) / 255.f;
      float b = (p & 255) * (1.f - ia) + c[0], g = ((p >> 8) & 255) * (1.f - ia) + c[1], r = ((p >> 16) & 255) * (1.f - ia) + c[2];
      a = a + (1.f - a) * ia;
      px[Y * WL_N + X] = ((UINT32)(a * 255.f) << 24) | ((UINT32)fminf(r, 255.f) << 16) | ((UINT32)fminf(g, 255.f) << 8) | (UINT32)fminf(b, 255.f);
    }
    return true;
  };
  for (int k = 0; k < 9; ++k) if (g_drItems[k].used) {
    float ang = k * 40.f * d2r, rc = (RO + RI) * 0.5f + 6.f;
    blit(k, C + rc * sinf(ang), C - rc * cosf(ang), 1.25f, false);
  }
  if (g_drSel >= 0 && g_drItems[g_drSel].used) blit(g_drSel, C, C, 1.7f, true);
  memset(mask, 0, WL_N * WL_N * 4);
  SetGraphicsMode(dc, GM_COMPATIBLE); SetBkMode(dc, TRANSPARENT); SetTextAlign(dc, TA_LEFT | TA_TOP);
  static HFONT fNum = theme::MakeFont(26, true);
  for (int pass = 0; pass < 2; ++pass) {                            // 0 : contour (R), 1 : lettres (G)
    SetTextColor(dc, pass == 0 ? RGB(255, 0, 0) : RGB(0, 255, 0));
    for (int oy = -2; oy <= 2; oy += 2) for (int ox = -2; ox <= 2; ox += 2) {
      if (pass == 1 && (ox || oy)) continue;
      if (pass == 0 && !ox && !oy) continue;
      for (int k = 0; k < 9; ++k) {
        if (!g_drItems[k].used || g_drItems[k].count <= 1) continue;   // quantite des objets empiles
        float ang = k * 40.f * d2r, rc = (RO + RI) * 0.5f + 6.f;
        int cx = (int)(C + rc * sinf(ang)) + ox, cy = (int)(C - rc * cosf(ang)) + oy;
        wchar_t t[16]; swprintf_s(t, L"x%d", g_drItems[k].count);
        SelectObject(dc, fNum); RECT rq{ cx + 16, cy + 18, cx + 76, cy + 48 }; DrawTextW(dc, t, -1, &rq, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
      }
    }
  }
  GdiFlush();
  ApplyTextMask(px, mask, WL_N * WL_N, 0.93f, 0.935f, 0.945f);
}
static DWORD WINAPI WheelThread(void*) {
  for (;;) { WaitForSingleObject(g_drGo, INFINITE); DrawWheel(g_drPx, g_drDc, (UINT32*)g_drBits); g_drState = 2; }
}
static uint32_t AddWheelLayer(ID3D11DeviceContext* ctx, const XrCompositionLayerBaseHeader** layers, uint32_t n) {
  if (!g_wheelOpen || g_pointing) return n;
  if (!g_scWheel.h && !EnsureSc(g_scWheel, WL_N, WL_N, "roue de selection")) return n;
  WheelUpdateSel();
  if (!g_drGo) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = WL_N; bi.bmiHeader.biHeight = -(LONG)WL_N;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    g_drDc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(g_drDc, &bi, DIB_RGB_COLORS, &g_drBits, nullptr, 0);
    if (!bmp || !g_drBits) { DeleteDC(g_drDc); return n; }
    SelectObject(g_drDc, bmp); g_drPx = new UINT32[WL_N * WL_N];
    g_drGo = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (HANDLE t = CreateThread(nullptr, 0, WheelThread, nullptr, 0, nullptr)) CloseHandle(t);
  }
  if (g_drState == 2) {   // image prete : envoi au casque
    uint32_t idx = 0;
    if (XR_SUCCEEDED(AcquireImage(g_scWheel, &idx))) {
      XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
      bool ok = XR_SUCCEEDED(xrWaitSwapchainImage(g_scWheel.h, &wi));
      if (ok) ctx->UpdateSubresource(g_scWheel.img[idx].texture, 0, nullptr, g_drPx, WL_N * 4, 0);
      if (XR_SUCCEEDED(xrReleaseSwapchainImage(g_scWheel.h, nullptr)) && ok) g_wheelReady = true;
    }
    g_drState = 0;
  }
  if (g_wheelDirty && g_drState == 0) {   // rien en cours : on lance le dessin de l'etat actuel
    g_wheelDirty = false; g_drSel = g_wheelSel; memcpy(g_drItems, g_wlItems, sizeof g_drItems);
    for (int k = 0; k < 9; ++k) g_drHas[k] = Bridge_GetBeltIcon(k, g_drIcon[k]);
    g_drState = 1; SetEvent(g_drGo);
  }
  if (!g_wheelReady) return n;
  float q[4]; QuatFromBasis(g_wlX, g_wlY, g_wlN, q);
  XrCompositionLayerQuad& L = g_wheelQ; L = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  L.space = g_space; L.eyeVisibility = XR_EYE_VISIBILITY_BOTH; L.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  L.subImage.swapchain = g_scWheel.h; L.subImage.imageRect = { {0, 0}, {(int32_t)WL_N, (int32_t)WL_N} };
  L.pose.orientation = { q[0], q[1], q[2], q[3] }; L.pose.position = { g_wlC.x, g_wlC.y, g_wlC.z };
  L.size = { WL_DIAM, WL_DIAM };
  layers[n++] = (const XrCompositionLayerBaseHeader*)&L;
  return n;
}

bool Xr_CreateSession(ID3D11Device* dev) {
  XrGraphicsBindingD3D11KHR gb{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR}; gb.device = dev;
  XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO}; sci.next = &gb; sci.systemId = g_sys;
  XR_CHECK(xrCreateSession(g_inst, &sci, &g_sess));
  XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; rs.poseInReferenceSpace.orientation.w = 1.f;
  XR_CHECK(xrCreateReferenceSpace(g_sess, &rs, &g_space));
  rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
  XR_CHECK(xrCreateReferenceSpace(g_sess, &rs, &g_viewSpace));
  rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
  if (XR_FAILED(xrCreateReferenceSpace(g_sess, &rs, &g_stage))) { g_stage = XR_NULL_HANDLE; Log("OpenXR: espace STAGE indisponible (taille du joueur non mesurable)"); }
  g_phase = Phase::SessionCreated;
  Log("OpenXR: session creee");
  InitInput();
  InitBody();
  return true;
}

static void DestroySc(Sc& s) { if (s.h) xrDestroySwapchain(s.h); s = Sc{}; }

static bool EnsureSc(Sc& s, UINT w, UINT h, const char* tag) {
  if (s.h && s.w == w && s.ht == h) return true;
  DestroySc(s);
  uint32_t n = 0; xrEnumerateSwapchainFormats(g_sess, 0, &n, nullptr);
  std::vector<int64_t> f(n); xrEnumerateSwapchainFormats(g_sess, n, &n, f.data());
  // BGRA8 (meme famille que la texture source) ; sRGB d'abord : le runtime decode puis re-encode (identite).
  int64_t want[] = { DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM };
  int64_t fmt = 0;
  for (int64_t w1 : want) { for (int64_t x : f) if (x == w1) { fmt = w1; break; } if (fmt) break; }
  if (!fmt) { Log("OpenXR: aucun format BGRA8 propose par le runtime (%u formats)", n); return false; }
  XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
  sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
  sc.format = fmt; sc.sampleCount = 1; sc.width = w; sc.height = h; sc.faceCount = 1; sc.arraySize = 1; sc.mipCount = 1;
  XR_CHECK(xrCreateSwapchain(g_sess, &sc, &s.h));
  uint32_t cnt = 0; xrEnumerateSwapchainImages(s.h, 0, &cnt, nullptr);
  s.img.assign(cnt, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
  XR_CHECK(xrEnumerateSwapchainImages(s.h, cnt, &cnt, (XrSwapchainImageBaseHeader*)s.img.data()));
  s.w = w; s.ht = h;
  Log("OpenXR: swapchain %s %ux%u format DXGI %d, %u images", tag, w, h, (int)fmt, cnt);
  return true;
}

static void PollEvents() {
  for (;;) {
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    if (xrPollEvent(g_inst, &ev) != XR_SUCCESS) break;
    if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) { g_menuPlaced = false; g_hudFrozen = false; Log("OpenXR: recentrage (bouton Meta) -> fenetres replacees"); }
    if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
      auto* s = (XrEventDataSessionStateChanged*)&ev;
      Log("OpenXR: etat session -> %d", (int)s->state);
      if (s->state == XR_SESSION_STATE_READY) {
        XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        XrResult r = xrBeginSession(g_sess, &bi);
        if (XR_SUCCEEDED(r)) { g_running = true; Log("OpenXR: session demarree"); } else LogXr("xrBeginSession", r);
      } else if (s->state == XR_SESSION_STATE_STOPPING) {
        xrEndSession(g_sess); g_running = false; Log("OpenXR: session arretee");
      } else if (s->state == XR_SESSION_STATE_EXITING || s->state == XR_SESSION_STATE_LOSS_PENDING) {
        g_running = false; g_phase = Phase::Disabled; Log("OpenXR: session terminee/perdue -> desactive");
      }
    }
  }
}

static double g_waitMs = 0; static int g_waitN = 0; static float g_periodMs = 0.f;   // mesures : temps bloque dans xrWaitFrame
void Xr_TakeWaitStats(float* avgMs, int* n, float* periodMs) {
  *avgMs = g_waitN ? (float)(g_waitMs / g_waitN) : 0.f; *n = g_waitN; *periodMs = g_periodMs; g_waitMs = 0; g_waitN = 0;
}
// Attend la prochaine image du casque et memorise le timing + la pose de la tete.
static bool BeginXrFrame(XrFrameState& fs) {
  if (g_phase != Phase::SessionCreated) return false;
  PollEvents();
  if (!g_running) return false;
  fs = XrFrameState{XR_TYPE_FRAME_STATE};
  LARGE_INTEGER wq0, wq1, wqf; QueryPerformanceCounter(&wq0);
  if (XR_FAILED(xrWaitFrame(g_sess, nullptr, &fs))) return false;
  QueryPerformanceCounter(&wq1); QueryPerformanceFrequency(&wqf);
  g_waitMs += 1000.0 * (double)(wq1.QuadPart - wq0.QuadPart) / (double)wqf.QuadPart; ++g_waitN;
  if (fs.predictedDisplayPeriod > 0) g_periodMs = (float)(fs.predictedDisplayPeriod / 1e6);
  if (XR_FAILED(xrBeginFrame(g_sess, nullptr))) return false;
  g_predTime = fs.predictedDisplayTime; g_period = fs.predictedDisplayPeriod;

  XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
  XrTime t = g_predTime + (g_period > 0 ? g_period : 0);
  XrResult lr = xrLocateSpace(g_viewSpace, g_space, t, &loc);
  const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
  g_headValid = XR_SUCCEEDED(lr) && (loc.locationFlags & need) == need;
  if (g_headValid) {
    g_headPos[0] = loc.pose.position.x; g_headPos[1] = loc.pose.position.y; g_headPos[2] = loc.pose.position.z;
    g_headQuat[0] = loc.pose.orientation.x; g_headQuat[1] = loc.pose.orientation.y;
    g_headQuat[2] = loc.pose.orientation.z; g_headQuat[3] = loc.pose.orientation.w;
  }
  if (g_stage) { XrSpaceLocation l2{XR_TYPE_SPACE_LOCATION}; g_eyeFloorValid = XR_SUCCEEDED(xrLocateSpace(g_viewSpace, g_stage, t, &l2)) && (l2.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT); if (g_eyeFloorValid) g_eyeFloor = l2.pose.position.y; }
  PollInput(t);
  return true;
}

// pose d'une couche exprimee dans l'espace de rendu (certaines sont attachees a la tete ou a une manette)
static bool InWorld(XrSpace sp, const XrPosef& p, XrTime t, float pos[3], float quat[4]) {
  if (sp == g_space) { pos[0] = p.position.x; pos[1] = p.position.y; pos[2] = p.position.z; quat[0] = p.orientation.x; quat[1] = p.orientation.y; quat[2] = p.orientation.z; quat[3] = p.orientation.w; return true; }
  XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
  const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
  if (XR_FAILED(xrLocateSpace(sp, g_space, t, &loc)) || (loc.locationFlags & need) != need) return false;
  const XrQuaternionf a = loc.pose.orientation, b = p.orientation;
  const XrVector3f v = p.position;
  const float tx = 2.f * (a.y * v.z - a.z * v.y), ty = 2.f * (a.z * v.x - a.x * v.z), tz = 2.f * (a.x * v.y - a.y * v.x);
  pos[0] = loc.pose.position.x + v.x + a.w * tx + a.y * tz - a.z * ty;
  pos[1] = loc.pose.position.y + v.y + a.w * ty + a.z * tx - a.x * tz;
  pos[2] = loc.pose.position.z + v.z + a.w * tz + a.x * ty - a.y * tx;
  quat[0] = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
  quat[1] = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
  quat[2] = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
  quat[3] = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
  return true;
}

static void RecordFrame(XrTime t, const XrCompositionLayerBaseHeader* const* layers, uint32_t n) {
  RecLayer out[32]; int m = 0;
  RecCam cam{ { g_headPos[0], g_headPos[1], g_headPos[2] }, { g_headQuat[0], g_headQuat[1], g_headQuat[2], g_headQuat[3] }, 0.8f, 0.8f };   // menus : champ fixe autour de la tete
  auto sub = [&](RecLayer& L, const XrSwapchainSubImage& s) { L.tex = TexOf(s.swapchain); L.rx = s.imageRect.offset.x; L.ry = s.imageRect.offset.y; L.rw = s.imageRect.extent.width; L.rh = s.imageRect.extent.height; };
  auto alpha = [](RecLayer& L, XrCompositionLayerFlags f) { L.blend = (f & XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT) != 0; L.straight = (f & XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT) != 0; };
  for (uint32_t i = 0; i < n && m < 32; ++i) {
    RecLayer L{};
    if (layers[i]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {   // l'oeil gauche : un plan qui remplit exactement son champ
      const XrCompositionLayerProjectionView& v = ((const XrCompositionLayerProjection*)layers[i])->views[0];
      const float tx = tanf(v.fov.angleRight), ty = tanf(v.fov.angleUp);
      XrPosef p = v.pose; float pos[3], q[4];
      if (!InWorld(g_space, p, t, pos, q)) continue;
      memcpy(cam.pos, pos, sizeof pos); memcpy(cam.quat, q, sizeof q); cam.tanX = tx * 0.85f; cam.tanY = ty * 0.85f;   // un peu recadre : bords moins deformes
      p.position = { 0.f, 0.f, -1.f }; p.orientation = { 0.f, 0.f, 0.f, 1.f };
      const float fx = 2.f * (q[1] * -1.f - q[2] * 0.f), fy = 2.f * (q[2] * 0.f - q[0] * -1.f), fz = 2.f * (q[0] * 0.f - q[1] * 0.f);
      L.pos[0] = pos[0] + q[3] * fx + q[1] * fz - q[2] * fy;
      L.pos[1] = pos[1] + q[3] * fy + q[2] * fx - q[0] * fz;
      L.pos[2] = pos[2] - 1.f + q[3] * fz + q[0] * fy - q[1] * fx;
      memcpy(L.quat, q, sizeof q); L.w = 2.f * tx; L.h = 2.f * ty; sub(L, v.subImage);
    } else if (layers[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
      const XrCompositionLayerQuad& q = *(const XrCompositionLayerQuad*)layers[i];
      if (q.eyeVisibility == XR_EYE_VISIBILITY_RIGHT || !InWorld(q.space, q.pose, t, L.pos, L.quat)) continue;
      L.w = q.size.width; L.h = q.size.height; sub(L, q.subImage); alpha(L, q.layerFlags);
    } else if (layers[i]->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR) {
      const XrCompositionLayerCylinderKHR& c = *(const XrCompositionLayerCylinderKHR*)layers[i];
      if (c.eyeVisibility == XR_EYE_VISIBILITY_RIGHT || !InWorld(c.space, c.pose, t, L.pos, L.quat)) continue;
      L.cyl = true; L.radius = c.radius; L.angle = c.centralAngle; L.aspect = c.aspectRatio; sub(L, c.subImage); alpha(L, c.layerFlags);
    } else continue;
    if (L.tex) out[m++] = L;
  }
  Rec_Frame(cam, out, m);
}

static void EndXrFrame(const XrFrameState& fs, const XrCompositionLayerBaseHeader* const* layers, uint32_t n, const char* tag, unsigned& counter) {
  XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
  ei.displayTime = fs.predictedDisplayTime; ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  ei.layerCount = n; ei.layers = n ? layers : nullptr;
  if (n && Rec_Due()) RecordFrame(fs.predictedDisplayTime, layers, n);
  XrResult r = xrEndFrame(g_sess, &ei);
  if (XR_FAILED(r) && g_wristInFrame && !g_wristOff) { g_wristOff = true; Log("OpenXR: plaque PV/mana refusee par le runtime -> desactivee"); }
  g_wristInFrame = false;
  if (XR_FAILED(r)) {   // journal limite : une ligne par seconde au plus
    static DWORD nextLog = 0; static int skipped = 0; DWORD nw = GetTickCount();
    if ((int)(nw - nextLog) >= 0) { if (skipped) Log("OpenXR: (%d echecs xrEndFrame non journalises)", skipped); skipped = 0; nextLog = nw + 1000; LogXr("xrEndFrame", r); }
    else ++skipped;
  }
  else if (++counter == 1 || counter % 1200 == 0) Log("OpenXR: frame %s #%u soumise (layers=%u)", tag, counter, n);
}

static bool CopyToSc(Sc& s, ID3D11DeviceContext* ctx, ID3D11Texture2D* src) {
  uint32_t idx = 0;
  if (XR_FAILED(AcquireImage(s, &idx))) return false;
  XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
  bool ok = XR_SUCCEEDED(xrWaitSwapchainImage(s.h, &wi));
  if (ok) ctx->CopyResource(s.img[idx].texture, src);
  xrReleaseSwapchainImage(s.h, nullptr);
  return ok;
}

void Xr_FrameQuad(ID3D11DeviceContext* ctx, ID3D11Texture2D* src, UINT w, UINT h) {
  XrFrameState fs;
  if (!BeginXrFrame(fs)) return;
  g_stereoTick = 0;
  XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  const XrCompositionLayerBaseHeader* layers[32];
  uint32_t n = 0;
  g_aspect = (float)h / (float)w;
  if (fs.shouldRender && src && EnsureSc(g_scQuad, w, h, "quad") && CopyToSc(g_scQuad, ctx, src)) {
    if (g_headValid) {
      const float x = g_headQuat[0], y = g_headQuat[1], z = g_headQuat[2], wq = g_headQuat[3];
      const float headYaw = atan2f(2.f * (x * z + y * wq), 1.f - 2.f * (x * x + y * y));   // lacet de la tete (positif = vers la gauche)
      // On (re)place le plan : au premier affichage, quand la tete a bouge de plus de 0,5 m (casque enfile, assis/debout)
      // ou quand le joueur s'est retourne (> 100 deg). Sinon il reste fixe dans la piece.
      float dx = g_headPos[0] - g_menuHead[0], dy = g_headPos[1] - g_menuHead[1], dz = g_headPos[2] - g_menuHead[2];
      float dyaw = fabsf(atan2f(sinf(headYaw - g_menuYaw), cosf(headYaw - g_menuYaw)));
      const bool fixedNow = WinFixedNow(); const float wantYaw = fixedNow ? 0.f : headYaw;
      if (!g_menuPlaced || dx*dx + dy*dy + dz*dz > 0.25f || (!fixedNow && dyaw > 1.745f) || (fixedNow && g_menuYaw != 0.f)) {
        g_menuYaw = wantYaw;
        g_menuPos[0] = g_headPos[0] - sinf(g_menuYaw) * g_menuDist;
        g_menuPos[1] = g_headPos[1];
        g_menuPos[2] = g_headPos[2] - cosf(g_menuYaw) * g_menuDist;
        for (int i = 0; i < 3; ++i) g_menuHead[i] = g_headPos[i];
        g_menuPlaced = true;
        Log("OpenXR: plan menu place a %.2f %.2f %.2f m (lacet %.1f deg)", g_menuPos[0], g_menuPos[1], g_menuPos[2], g_menuYaw * 57.29578f);
      }
    }
    {
      Plane mp; static XrCompositionLayerCylinderKHR menuCyl;
      if (CurrentPlane(&mp)) layers[n++] = SurfaceLayer(mp, quad, menuCyl, g_scQuad.h, (int)w, (int)h, 0);
    }
    n = AddMenuEmblem(ctx, layers, n);
    n = AddPointerLayers(ctx, layers, n);
    n = AddCalibLayer(ctx, layers, n);
    n = AddVignette(ctx, layers, n);
    n = AddFps(ctx, layers, n);
    n = AddBladeBar(ctx, layers, n);
  }
  EndXrFrame(fs, layers, n, "quad", g_frameNo);
}

void Xr_SetHudCurved(bool on) { g_hudCurved = on; }
void Xr_SetPointScale(float k) { if (k >= 0.5f && k <= 4.f) g_pointScale = k; }
void Xr_SetHudLayout(float distance, float width) { if (distance > 0.2f) g_hudDist = distance; if (width > 0.1f) g_hudWidth = width; }

bool Xr_FrameStereo(ID3D11DeviceContext* ctx, ID3D11Texture2D* const tex[2], const StereoEye eyes[2], ID3D11Texture2D* hud, UINT w, UINT h, UINT ew, UINT eh) {
  XrFrameState fs;
  if (!BeginXrFrame(fs)) return false;
  g_stereoTick = GetTickCount();
  g_menuPlaced = false;                                // au prochain menu, on le replace devant le joueur
  XrCompositionLayerProjection proj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
  XrCompositionLayerProjectionView pv[2]{};
  XrCompositionLayerQuad hudQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
  const XrCompositionLayerBaseHeader* layers[32];
  uint32_t n = 0;
  g_aspect = (float)h / (float)w;
  bool ok = fs.shouldRender;
  for (int e = 0; ok && e < 2; ++e)
    ok = EnsureSc(g_scEye[e], ew, eh, e ? "oeil droit" : "oeil gauche") && CopyToSc(g_scEye[e], ctx, tex[e]);   // yeux : taille de sortie (FSR)
  if (ok) {
    for (int e = 0; e < 2; ++e) {
      pv[e].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
      pv[e].pose.orientation = { eyes[e].quat[0], eyes[e].quat[1], eyes[e].quat[2], eyes[e].quat[3] };
      pv[e].pose.position = { eyes[e].pos[0], eyes[e].pos[1], eyes[e].pos[2] };
      pv[e].fov = { -eyes[e].hh, eyes[e].hh, eyes[e].hv, -eyes[e].hv };   // gauche, droite, haut, bas
      pv[e].subImage.swapchain = g_scEye[e].h;
      pv[e].subImage.imageRect = { {0, 0}, {(int32_t)ew, (int32_t)eh} };
    }
    proj.layerFlags = 0; proj.space = g_space; proj.viewCount = 2; proj.views = pv;
    layers[n++] = (const XrCompositionLayerBaseHeader*)&proj;
    if (hud && EnsureSc(g_scHud, w, h, "HUD") && CopyToSc(g_scHud, ctx, hud)) {
      hudQuad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;   // alpha pre-multiplie
      hudQuad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      hudQuad.subImage.swapchain = g_scHud.h;
      hudQuad.subImage.imageRect = { {0, 0}, {(int32_t)w, (int32_t)h} };
      if (g_hudFrozen) {   // pointage (inventaire, menu) : surface fixe dans la piece (cylindre ou plan)
        Plane fp; static XrCompositionLayerCylinderKHR frozenCyl;
        if (CurrentPlane(&fp)) layers[n++] = SurfaceLayer(fp, hudQuad, frozenCyl, g_scHud.h, (int)w, (int)h, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
      } else {
        float qz[4]; RollCorrection(qz);                                           // HUD toujours a l'horizontale (sans roulis)
        if (g_cylOk && g_hudCurved) {
          // Cylindre centre sur la tete : meme taille angulaire que le plan plat, mais les bords restent a distance constante.
          static XrCompositionLayerCylinderKHR cyl;
          cyl = XrCompositionLayerCylinderKHR{XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
          cyl.layerFlags = hudQuad.layerFlags; cyl.space = g_viewSpace; cyl.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
          cyl.subImage = hudQuad.subImage;
          cyl.pose.orientation = { qz[0], qz[1], qz[2], qz[3] }; cyl.pose.position = { 0.f, 0.f, 0.f };
          cyl.radius = g_hudDist;
          cyl.centralAngle = 2.f * atanf(g_hudWidth / (2.f * g_hudDist));
          float height = g_hudWidth * (float)h / (float)w;
          cyl.aspectRatio = (cyl.centralAngle * cyl.radius) / height;
          layers[n++] = (const XrCompositionLayerBaseHeader*)&cyl;
        } else {
          hudQuad.space = g_viewSpace;                                             // plan fixe devant le visage
          hudQuad.pose.orientation = { qz[0], qz[1], qz[2], qz[3] }; hudQuad.pose.position = { 0.f, 0.f, -g_hudDist };
          hudQuad.size = { g_hudWidth, g_hudWidth * (float)h / (float)w };
          layers[n++] = (const XrCompositionLayerBaseHeader*)&hudQuad;
        }
      }
    }
    n = AddMenuEmblem(ctx, layers, n);
    n = AddPointerLayers(ctx, layers, n);
    n = AddAimLayers(ctx, layers, n);
    n = AddWristLayer(ctx, layers, n);
    n = AddTargetLabel(ctx, layers, n);
    n = AddWheelLayer(ctx, layers, n);
    n = AddCalibLayer(ctx, layers, n);
    n = AddVignette(ctx, layers, n);
    n = AddFps(ctx, layers, n);
    n = AddWeaponHelp(ctx, layers, n);
    n = AddStealth(ctx, layers, n);
    n = AddVitals(ctx, layers, n);
    n = AddBladeBar(ctx, layers, n);
  }
  EndXrFrame(fs, layers, n, "stereo", g_stereoNo);
  return true;
}

bool Xr_EyeHeight(float* h) { if (!g_eyeFloorValid || g_eyeFloor < 0.5f || g_eyeFloor > 2.4f) return false; *h = g_eyeFloor; return true; }
bool Xr_GetHead(float pos[3], float quat[4]) {
  if (!g_headValid) return false;
  for (int i = 0; i < 3; ++i) pos[i] = g_headPos[i];
  for (int i = 0; i < 4; ++i) quat[i] = g_headQuat[i];
  return true;
}


bool Xr_GetEyePose(int eye, float pos[3], float quat[4], float* hfovTotal) {
  if (g_phase != Phase::SessionCreated || !g_running || g_predTime == 0) return false;
  XrViewLocateInfo vi{XR_TYPE_VIEW_LOCATE_INFO};
  vi.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  // L'image rendue maintenant sera affichee ~2 images HMD plus tard (readback asynchrone + pipeline).
  vi.displayTime = g_predTime + 2 * (g_period > 0 ? g_period : 0);
  vi.space = g_space;
  XrViewState vs{XR_TYPE_VIEW_STATE};
  XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
  uint32_t n = 0;
  if (XR_FAILED(xrLocateViews(g_sess, &vi, &vs, 2, &n, v)) || n < 2) return false;
  const XrViewStateFlags need = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
  if ((vs.viewStateFlags & need) != need) return false;
  pos[0] = v[eye].pose.position.x; pos[1] = v[eye].pose.position.y; pos[2] = v[eye].pose.position.z;
  quat[0] = v[eye].pose.orientation.x; quat[1] = v[eye].pose.orientation.y;
  quat[2] = v[eye].pose.orientation.z; quat[3] = v[eye].pose.orientation.w;
  if (hfovTotal) *hfovTotal = fminf(v[0].fov.angleRight - v[0].fov.angleLeft, v[1].fov.angleRight - v[1].fov.angleLeft);
  {   // champ de vision reel (demi-angles symetriques couvrant les deux yeux)
    float hh = 0.f, hv = 0.f;
    for (int e = 0; e < 2; ++e) {
      hh = fmaxf(hh, fmaxf(-v[e].fov.angleLeft, v[e].fov.angleRight));
      hv = fmaxf(hv, fmaxf(v[e].fov.angleUp, -v[e].fov.angleDown));
    }
    g_hmdHH = hh; g_hmdHV = hv;
    static bool logged = false;
    if (!logged) { logged = true;
      Log("OpenXR: champ de vision du casque : oeil G gauche %.1f droite %.1f haut %.1f bas %.1f | oeil D gauche %.1f droite %.1f haut %.1f bas %.1f deg -> symetrique %.1f x %.1f deg",
          v[0].fov.angleLeft * 57.2958f, v[0].fov.angleRight * 57.2958f, v[0].fov.angleUp * 57.2958f, v[0].fov.angleDown * 57.2958f,
          v[1].fov.angleLeft * 57.2958f, v[1].fov.angleRight * 57.2958f, v[1].fov.angleUp * 57.2958f, v[1].fov.angleDown * 57.2958f,
          2.f * hh * 57.2958f, 2.f * hv * 57.2958f); }
  }
  return true;
}
bool Xr_GetHmdFov(float* halfH, float* halfV) { if (g_hmdHH <= 0.f || g_hmdHV <= 0.f) return false; *halfH = g_hmdHH; *halfV = g_hmdHV; return true; }

void Xr_Shutdown() {
  DestroySc(g_scQuad); DestroySc(g_scHud); DestroySc(g_scLine); DestroySc(g_scDot); DestroySc(g_scUi); DestroySc(g_scWrist); DestroySc(g_scWheel); DestroySc(g_scEmb); DestroySc(g_scTgt); DestroySc(g_scCal); DestroySc(g_scEye[0]); DestroySc(g_scEye[1]);
  if (g_stage) xrDestroySpace(g_stage);
  if (g_viewSpace) xrDestroySpace(g_viewSpace);
  if (g_space) xrDestroySpace(g_space);
  if (g_sess)  xrDestroySession(g_sess);
  if (g_inst)  xrDestroyInstance(g_inst);
  g_viewSpace = g_space = XR_NULL_HANDLE; g_sess = XR_NULL_HANDLE; g_inst = XR_NULL_HANDLE;
}
}
