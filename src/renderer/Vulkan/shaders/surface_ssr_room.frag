#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_terminate_invocation : require

// The room's baked cube on every smooth surface, without rays (r_surfaceRoomCubes).
#define SURFACE_SSR_MODE SURFACE_SSR_ROOM
#include "surface_ssr_pass.glsl"
