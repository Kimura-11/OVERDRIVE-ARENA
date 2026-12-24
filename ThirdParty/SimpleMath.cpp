//==============================================================================
// SimpleMath.cpp
//
//   Storage definitions for the "static const" constants declared in
//   SimpleMath.h (Vector2/Vector3/Vector4::Zero/One/UnitX/.../Matrix::Identity/
//   Quaternion::Identity, etc).
//
//   SimpleMath.h/.inl only DECLARE these members; a .cpp providing the actual
//   storage is required or the linker fails with "unresolved external symbol"
//   for every one of them (Quaternion::Identity, Matrix::Identity, Vector3::Up,
//   ...) as soon as any code uses them. Both source templates
//   ("20260420-GM11-hinagata" and "SPGYSampleBase") only shipped SimpleMath.h
//   and SimpleMath.inl, without this file, so this project could never have
//   linked successfully either - this recreates the standard DirectXTK
//   SimpleMath.cpp content that matches the declarations in SimpleMath.h.
//==============================================================================
#include "SimpleMath.h"

using namespace DirectX;
using namespace DirectX::SimpleMath;

const Vector2 Vector2::Zero = { 0.f, 0.f };
const Vector2 Vector2::One = { 1.f, 1.f };
const Vector2 Vector2::UnitX = { 1.f, 0.f };
const Vector2 Vector2::UnitY = { 0.f, 1.f };

const Vector3 Vector3::Zero = { 0.f, 0.f, 0.f };
const Vector3 Vector3::One = { 1.f, 1.f, 1.f };
const Vector3 Vector3::UnitX = { 1.f, 0.f, 0.f };
const Vector3 Vector3::UnitY = { 0.f, 1.f, 0.f };
const Vector3 Vector3::UnitZ = { 0.f, 0.f, 1.f };
const Vector3 Vector3::Up = { 0.f, 1.f, 0.f };
const Vector3 Vector3::Down = { 0.f, -1.f, 0.f };
const Vector3 Vector3::Right = { 1.f, 0.f, 0.f };
const Vector3 Vector3::Left = { -1.f, 0.f, 0.f };
const Vector3 Vector3::Forward = { 0.f, 0.f, -1.f };
const Vector3 Vector3::Backward = { 0.f, 0.f, 1.f };

const Vector4 Vector4::Zero = { 0.f, 0.f, 0.f, 0.f };
const Vector4 Vector4::One = { 1.f, 1.f, 1.f, 1.f };
const Vector4 Vector4::UnitX = { 1.f, 0.f, 0.f, 0.f };
const Vector4 Vector4::UnitY = { 0.f, 1.f, 0.f, 0.f };
const Vector4 Vector4::UnitZ = { 0.f, 0.f, 1.f, 0.f };
const Vector4 Vector4::UnitW = { 0.f, 0.f, 0.f, 1.f };

const Matrix Matrix::Identity = { 1.f, 0.f, 0.f, 0.f,
                                   0.f, 1.f, 0.f, 0.f,
                                   0.f, 0.f, 1.f, 0.f,
                                   0.f, 0.f, 0.f, 1.f };

const Quaternion Quaternion::Identity = { 0.f, 0.f, 0.f, 1.f };
