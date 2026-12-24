#pragma once
//==============================================================================
// cplane.h
//
//   Plane: a plane equation (a*x + b*y + c*z + d = 0), used only by
//   Collision::LinetoPlaneCross() in collision.h/.cpp.
//
//   This file did not exist in either of the original templates
//   ("20260420-GM11-hinagata" and "SPGYSampleBase") even though
//   system/collision.h has always included "cplane.h" and collision.cpp
//   accesses plane.a / plane.b / plane.c / plane.d - so the original
//   project could never have compiled this file either. Recreated here
//   with the minimal members collision.cpp actually uses, in the same
//   plain-struct style as the other math types in this project.
//==============================================================================

struct Plane
{
	float a = 0.0f;
	float b = 0.0f;
	float c = 0.0f;
	float d = 0.0f;
};
