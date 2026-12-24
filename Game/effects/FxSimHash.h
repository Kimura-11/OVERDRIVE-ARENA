#pragma once
//==============================================================================
// FxSimHash.h
//
//   FX_SIM(ブーストエフェクトの粒子を固定dtで進めて、全粒子の値をハッシュにする検証用コマンド)で使う、
//   ビット単位のハッシュ(FNV-1a 64bit)。浮動小数点は値ではなくビット列で混ぜる(1ビットの違いも検出する)。
//   見た目・ゲームの経路では使わない。
//==============================================================================
#include <cstdint>
#include <cstring>
#include "../system/CommonTypes.h"

namespace FxSim {

	class Hash {
	public:
		void U32(uint32_t v)
		{
			for (int i = 0; i < 4; ++i) {
				m_h ^= static_cast<uint64_t>((v >> (8 * i)) & 0xFFu);
				m_h *= 1099511628211ull;
			}
		}
		void I32(int v) { U32(static_cast<uint32_t>(v)); }
		void Bool(bool b) { U32(b ? 1u : 0u); }
		void F32(float v)
		{
			uint32_t bits = 0;
			std::memcpy(&bits, &v, sizeof(bits));
			U32(bits);
		}
		void V3(const Vector3& v) { F32(v.x); F32(v.y); F32(v.z); }
		uint64_t Value() const { return m_h; }

	private:
		uint64_t m_h = 14695981039346656037ull;
	};

} // namespace FxSim
