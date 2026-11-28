/*
 * The part of glm this renderer uses (mat4, frustum, product), for compilers
 * whose C++ library lacks the C99 math functions glm needs (GCC 6.5 m68k).
 * Column-major like glm: m[column][row].
 */
#pragma once

namespace glm
{
	struct mat4
	{
		float m[4][4];
		mat4() : m{} {}
		constexpr mat4( float a0, float a1, float a2, float a3, float b0, float b1, float b2, float b3,
			float c0, float c1, float c2, float c3, float d0, float d1, float d2, float d3 )
			: m{ { a0, a1, a2, a3 }, { b0, b1, b2, b3 }, { c0, c1, c2, c3 }, { d0, d1, d2, d3 } } {}
		float* operator[]( int Column ) { return m[Column]; }
		const float* operator[]( int Column ) const { return m[Column]; }
	};

	inline mat4 operator*( const mat4& A, const mat4& B )
	{
		mat4 R;
		for( int c = 0; c < 4; c++ )
			for( int r = 0; r < 4; r++ )
				R.m[c][r] = A.m[0][r] * B.m[c][0] + A.m[1][r] * B.m[c][1] + A.m[2][r] * B.m[c][2] + A.m[3][r] * B.m[c][3];
		return R;
	}

	// glm::frustum with the default right-handed, -1..1 depth clip space.
	inline mat4 frustum( float Left, float Right, float Bottom, float Top, float Near, float Far )
	{
		mat4 R;
		R.m[0][0] = ( 2.f * Near ) / ( Right - Left );
		R.m[1][1] = ( 2.f * Near ) / ( Top - Bottom );
		R.m[2][0] = ( Right + Left ) / ( Right - Left );
		R.m[2][1] = ( Top + Bottom ) / ( Top - Bottom );
		R.m[2][2] = -( Far + Near ) / ( Far - Near );
		R.m[2][3] = -1.f;
		R.m[3][2] = -( 2.f * Far * Near ) / ( Far - Near );
		return R;
	}
}
