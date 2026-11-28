R""(

varying mediump vec3 vPosition;
#ifdef SF_Texture0
varying mediump vec2 vTexCoord0;
#endif
#ifdef SF_Texture1
varying mediump vec2 vTexCoord1;
#endif
#ifdef SF_Texture2
varying mediump vec2 vTexCoord2;
#endif
#ifdef SF_Texture3
varying mediump vec2 vTexCoord3;
#endif
#ifdef SF_VtxColor
varying lowp vec4 vVtxColor;
#endif
#ifdef SF_VtxFog
varying lowp vec4 vVtxFog;
#endif

uniform lowp float uBrightness;

#ifdef SF_Texture0
uniform sampler2D uTexture0;
#endif
#ifdef SF_Texture1
uniform sampler2D uTexture1;
#endif
#ifdef SF_Texture2
uniform sampler2D uTexture2;
#endif
#ifdef SF_Texture3
uniform sampler2D uTexture3;
#endif

#ifndef LIGHTMAP_OVERBRIGHT
#define LIGHTMAP_OVERBRIGHT 1.0
#endif

void main()
{
#if defined(SF_Fogmap) && !defined(SF_Texture0)
	lowp vec4 Out = vec4(0.0); // fog-only pass: the fog map alone
#else
	lowp vec4 Out = vec4(1.0);
#endif

#ifdef SF_Texture0
	lowp vec4 Texel0 = texture2D(uTexture0, vTexCoord0);
	Out = Texel0;
#endif

#ifdef SF_AlphaTest
	if( Out.a < 0.5 )
		discard;
#endif

#ifdef SF_Texture1
	lowp vec4 Texel1 = texture2D(uTexture1, vTexCoord1);
#ifdef SF_Lightmap
	// The MiniGL renderer's model (BrightnessCorrection.h): the 7-bit lightmap
	// times 4, clamped, scaled by 0.5+Brightness (SoftDrv), clamped again, so
	// lighting never brightens a texture beyond its own colour.
	Out.rgb *= min(min(Texel1.rgb * 4.0, 1.0) * (0.5 + uBrightness), 1.0);
#else
	Out *= Texel1;
#endif
#endif

	// Detail before fog, as the MiniGL renderer's passes (detail, then fog).
#ifdef SF_Texture3
	lowp vec4 Texel3 = texture2D(uTexture3, vTexCoord3) * 2.0;
#ifdef SF_Detail
	// Full strength at every distance and only darkening (2x, clamped), as
	// the MiniGL renderer's detail pass (ExpandMiniGLDetail).
	Out.rgb *= min(Texel3.rgb, 1.0);
#else
	Out.rgb *= Texel3.rgb;
#endif
#endif

#ifdef SF_Texture2
	lowp vec4 Texel2 = texture2D(uTexture2, vTexCoord2);
#ifdef SF_Fogmap
	Texel2 *= 2.0;
	Out.rgb = Texel2.rgb + Out.rgb * (1.0 - Texel2.a);
	Out.a = Texel2.a;
#else
	Out *= Texel2;
#endif
#endif

#ifdef SF_VtxColor
	Out *= vVtxColor;
#endif

#ifdef SF_VtxFog
	Out.rgb = vVtxFog.rgb + Out.rgb * (1.0 - vVtxFog.a);
#endif

	// Brightness scales the lightmaps only (above), as in the MiniGL renderer.

	gl_FragColor = Out;
}

)""
