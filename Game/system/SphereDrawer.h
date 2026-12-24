#pragma once

#include	"CommonTypes.h"
#include	"transform.h"

void SphereDrawerInit();
void SphereDrawerDraw(float radius, Color col, float ex, float ey, float ez);
// shadingStrength: 0=陰影なし(一様な色)、1=通常のライティング(SphereDrawerDrawと同じ)。ボール用。
void SphereDrawerDrawShaded(float radius, Color col, float ex, float ey, float ez, float shadingStrength);
void SphereDrawerDraw(SRT rts, Color col);
void SphereDrawerDraw(Matrix4x4 mtx, Color col);
void SphereDrawerDrawShadow(
	float radius,       // shadow size, matched to the sphere radius
	float groundY,      // ground Y height
	float ex, float ez, // shadow XZ position (matches the sphere position)
	Color shadowColor   // shadow color to subtract (e.g. Color(0.3f,0.3f,0.3f,1))
);

