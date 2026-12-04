/*------------------------------------------------------------------------------------
	Dependencies.
------------------------------------------------------------------------------------*/

#ifdef AMIGA_USE_OGLES2
// The Amiga headers define a signed BYTE which collides with UE1's BYTE
// (same as NOpenGLDrvPrivate.h does for MiniGL).
#ifdef EXEC_TYPES_H
#undef EXEC_TYPES_H
#endif
#define BYTE OGLES2AmigaByte
#include <proto/ogles2.h>
#include <GLES2/gl2ext.h>
#undef BYTE
#include "AmigaMat4.h"
#else
#include "glad.h"
#include "glm/matrix.hpp"
#endif
#include "RenderPrivate.h"

/*------------------------------------------------------------------------------------
	OpenGL rendering private definitions.
------------------------------------------------------------------------------------*/

enum EUniformIndex
{
	UF_Mtx,
	UF_Brightness,
	UF_Texture0,
	UF_Texture1,
	UF_Texture2,
	UF_Texture3,
	UF_Count
};

enum EShaderFlags : DWORD
{
	SF_Texture0  = 1 << 0,
	SF_Texture1  = 1 << 1,
	SF_Texture2  = 1 << 2,
	SF_Texture3  = 1 << 3,
	SF_VtxColor  = 1 << 4,
	SF_AlphaTest = 1 << 5,
	SF_Lightmap  = 1 << 6,
	SF_Fogmap    = 1 << 7,
	SF_Detail    = 1 << 8,
	SF_VtxFog    = 1 << 9,
	SF_Max       = SF_VtxFog,
	SF_Count     = 10,
};

enum EShaderAttribs
{
	AT_Position,
	AT_TexCoord0,
	AT_TexCoord1,
	AT_TexCoord2,
	AT_TexCoord3,
	AT_VtxColor,
	AT_VtxFog,
	AT_Count
};

//
// GLES2 renderer based on NOpenGLDrv.
//
class DLL_EXPORT UNOpenGLESRenderDevice : public URenderDevice
{
	DECLARE_CLASS_WITHOUT_CONSTRUCT(UNOpenGLESRenderDevice, URenderDevice, CLASS_Config)

	static constexpr INT MaxTexUnits = 4;

	// Options.
#ifdef AMIGA_USE_OGLES2
	BYTE TextureFilter; // 0=Nearest, 1=Bilinear: the MiniGL build's INI key, set by the menu
	FLOAT LastAutoFOV;
	FLOAT Anisotropy;    // INI: anisotropic filtering level, 0 or 1 = off
	FLOAT MaxAnisotropy; // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, 0 = not supported
	INT MSAA;            // INI: 0 or 4 (ogles2 context, takes effect at the next start)
	FLOAT FixedFOV;      // INI FOV=: used when AutoFOV is off
#else
	UBOOL NoFiltering;
#endif
	UBOOL UseBGRA;
	UBOOL Overbright;
	UBOOL DetailTextures;
	UBOOL UseVAO;
	UBOOL AutoFOV;
	INT SwapInterval;

	// All currently cached textures.
	struct FCachedTexture
	{
		GLuint Id;
		INT BaseMip;
		INT MaxLevel;
#ifdef AMIGA_USE_OGLES2
		// The two older texture objects of a texture that changes while it
		// is drawn (see SetTexture), 0 until used.
		GLuint Ring[2];
		INT RingPos;
#endif
	};
#ifdef AMIGA_USE_OGLES2
	// Hashed instead of TMap: TMap::Find is a linear search, and every light
	// and fog map has a cache id of its own (thousands per level), so
	// SetTexture took 11% of the frame on the PiStorm.
	struct FBindHash
	{
		TArray<QWORD> Keys;
		TArray<FCachedTexture> Values;
		TArray<INT> Buckets; // index + 1, 0 = empty; the size is a power of two
		INT Size() { return Keys.Num(); }
		static DWORD HashOf( QWORD Key )
		{
			DWORD H = (DWORD)Key ^ (DWORD)( Key >> 32 );
			H ^= H >> 16; H *= 0x45d9f3b; H ^= H >> 16;
			return H;
		}
		void Insert( INT Index )
		{
			const DWORD Mask = Buckets.Num() - 1;
			DWORD Slot = HashOf( Keys(Index) ) & Mask;
			while( Buckets(Slot) )
				Slot = ( Slot + 1 ) & Mask;
			Buckets(Slot) = Index + 1;
		}
		FCachedTexture* Find( QWORD Key )
		{
			if( !Buckets.Num() )
				return NULL;
			const DWORD Mask = Buckets.Num() - 1;
			for( DWORD Slot = HashOf( Key ) & Mask; Buckets(Slot); Slot = ( Slot + 1 ) & Mask )
				if( Keys(Buckets(Slot) - 1) == Key )
					return &Values(Buckets(Slot) - 1);
			return NULL;
		}
		FCachedTexture* Add( QWORD Key, const FCachedTexture& Value )
		{
			if( ( Keys.Num() + 1 ) * 4 > Buckets.Num() * 3 )
			{
				const INT NewSize = Buckets.Num() ? Buckets.Num() * 2 : 1024;
				Buckets.Empty();
				Buckets.AddZeroed( NewSize );
				for( INT i = 0; i < Keys.Num(); i++ )
					Insert( i );
			}
			const INT Index = Keys.AddItem( Key );
			Values.AddItem( Value );
			Insert( Index );
			return &Values(Index);
		}
		void Empty()
		{
			Keys.Empty();
			Values.Empty();
			Buckets.Empty();
		}
	};
	FBindHash BindMap;
#else
	TMap<QWORD, FCachedTexture> BindMap;
#endif
	TArray<GLuint> TexAlloc;

	// Currently bound textures.
	struct FTexInfo
	{
		QWORD CurrentCacheID;
		FLOAT UMult;
		FLOAT VMult;
		FLOAT UPan;
		FLOAT VPan;
	} TexInfo[MaxTexUnits];

	// All currently compiled shaders.
	struct FCachedShader
	{
		DWORD Flags;
		GLuint Prog;
		GLint Uniforms[UF_Count];
		UBOOL Attribs[AT_Count];
		DWORD NumFloats;
#ifdef AMIGA_USE_OGLES2
		DWORD MtxSerial;        // version of the matrix/brightness last
		DWORD BrightnessSerial; // given to this program
#endif
	};
	TMap<DWORD, FCachedShader> ShaderMap;

	BYTE UniformsChanged[UF_Count];

	// Currently bound shader.
	FCachedShader* ShaderInfo;

	// Texture upload buffer.
	BYTE* Compose;
	DWORD ComposeSize;

	// Vertex buffer.
	GLuint GLBuf;
	GLfloat* VtxData;
	GLfloat* VtxDataEnd;
	GLfloat* VtxDataPtr;
	DWORD VtxDataSize;
	DWORD VtxPolyVerts;
	UBOOL InPoly;

	// Index buffer.
	GLushort* IdxData;
	GLushort* IdxDataEnd;
	GLushort* IdxDataPtr;
	DWORD IdxDataSize;
	GLushort IdxCount;
	GLushort IdxBase;

	// Current state.
	DWORD CurrentShaderFlags;
	DWORD CurrentPolyFlags;
	FLOAT CurrentBrightness;
	FLOAT RProjZ, Aspect;
	FLOAT RFX2, RFY2;
	glm::mat4 MtxProj;
	glm::mat4 MtxMVP;
	FPlane ColorMod;

	struct FCachedSceneNode
	{
		FLOAT FovAngle;
		FLOAT FX, FY;
		INT X, Y;
		INT XB, YB;
		INT SizeX, SizeY;
	} CurrentSceneNode;

	// Constructors.
	UNOpenGLESRenderDevice();
	static void InternalClassInitializer( UClass* Class );

	// URenderDevice interface.
	virtual UBOOL Init( UViewport* InViewport ) override;
	virtual void Exit() override;
	virtual void PostEditChange() override;
	virtual void Flush() override;
	virtual UBOOL Exec( const char* Cmd, FOutputDevice* Out ) override;
	virtual void Lock( FPlane FlashScale, FPlane FlashFog, FPlane ScreenClear, DWORD RenderLockFlags, BYTE* InHitData, INT* InHitSize ) override;
	virtual void Unlock( UBOOL Blit ) override;
	virtual void DrawComplexSurface( FSceneNode* Frame, FSurfaceInfo& Surface, FSurfaceFacet& Facet ) override;
	virtual void DrawGouraudPolygon( FSceneNode* Frame, FTextureInfo& Texture, FTransTexture** Pts, INT NumPts, DWORD PolyFlags, FSpanBuffer* SpanBuffer ) override;
	virtual void DrawTile( FSceneNode* Frame, FTextureInfo& Texture, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL, FLOAT VL, FSpanBuffer* Span, FLOAT Z, FPlane Light, FPlane Fog, DWORD PolyFlags ) override;
	virtual void EndFlash() override;
	virtual void GetStats( char* Result ) override;
	virtual void Draw2DLine( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FVector P1, FVector P2 ) override;
	virtual void Draw2DPoint( FSceneNode* Frame, FPlane Color, DWORD LineFlags, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2 ) override;
	virtual void PushHit( const BYTE* Data, INT Count ) override;
	virtual void PopHit( INT Count, UBOOL bForce ) override;
	virtual void ReadPixels( FColor* Pixels ) override;
	virtual void ClearZ( FSceneNode* Frame ) override;

	// UNOpenGLESRenderDevice interface.
	void UpdateUniforms();
	GLuint CompileShader( GLenum Type, const char* Text );
	void BuildShaderText( DWORD ShaderFlags, FString& VSText, FString& FSText );
#ifdef AMIGA_USE_OGLES2
	void DumpShaders();
#endif
	FCachedShader* CreateShader( DWORD ShaderFlags );
	void SetShader( DWORD ShaderFlags );
	void SetSceneNode( FSceneNode* Frame );
	void SetBlend( DWORD PolyFlags, UBOOL InverseOrder = false );
	void SetTexture( INT TMU, FTextureInfo& Info, DWORD PolyFlags, FLOAT PanBias );
	void ResetTexture( INT TMU );
	void UploadTexture( FTextureInfo& Info, UBOOL Masked, UBOOL NewTexture );
	void UpdateTextureFilter( const FTextureInfo& Info, DWORD PolyFlags );
	void UpdateSwapInterval();

private:
	DWORD BoundAttribMask;
	DWORD MtxSerial, BrightnessSerial;
	// glActiveTexture only when the unit changes.
	INT ActiveUnit;
	inline void SetActiveUnit( INT TMU )
	{
		if( ActiveUnit != TMU )
		{
			glActiveTexture( GL_TEXTURE0 + TMU );
			ActiveUnit = TMU;
		}
	}
	void UnbindTexture( INT TMU );

	// Depth test state, changed only when it differs: canvas tiles turn it off,
	// and toggling it around every tile split the batches (each timedemo
	// character became a draw of its own).
	UBOOL DepthTestOff;
	inline void SetDepthTest( UBOOL On )
	{
		if( DepthTestOff == !On )
			return;
		FlushTriangles();
		if( On )
			glEnable( GL_DEPTH_TEST );
		else
			glDisable( GL_DEPTH_TEST );
		DepthTestOff = !On;
	}

	// Fixed function mode emulation.
	inline void FlushTriangles()
	{
		if( IdxCount )
		{
			check( IdxDataPtr <= IdxDataEnd );
			check( VtxDataPtr <= VtxDataEnd );
			if ( UseVAO )
				glBufferSubData( GL_ARRAY_BUFFER, 0, ( (BYTE*)VtxDataPtr - (BYTE*)VtxData ), VtxData );
			glDrawElements( GL_TRIANGLES, IdxDataPtr - IdxData, GL_UNSIGNED_SHORT, IdxData );
			IdxCount = 0;
		}
		VtxDataPtr = VtxData;
		IdxDataPtr = IdxData;
	}

	inline void BeginPoly()
	{
		VtxPolyVerts = 0;
		IdxBase = IdxCount;
	}

	inline void AttribFloat2( FLOAT X, FLOAT Y )
	{
		*VtxDataPtr++ = X;
		*VtxDataPtr++ = Y;
	}

	inline void AttribFloat2( const FLOAT *V )
	{
		*VtxDataPtr++ = V[0];
		*VtxDataPtr++ = V[1];
	}

	inline void AttribFloat3( FLOAT X, FLOAT Y, FLOAT Z )
	{
		*VtxDataPtr++ = X;
		*VtxDataPtr++ = Y;
		*VtxDataPtr++ = Z;
	}

	inline void AttribFloat3( const FLOAT* V )
	{
		*VtxDataPtr++ = V[0];
		*VtxDataPtr++ = V[1];
		*VtxDataPtr++ = V[2];
	}

	inline void AttribFloat4( FLOAT X, FLOAT Y, FLOAT Z, FLOAT W )
	{
		*VtxDataPtr++ = X;
		*VtxDataPtr++ = Y;
		*VtxDataPtr++ = Z;
		*VtxDataPtr++ = W;
	}

	inline void AttribFloat4( const FLOAT* V )
	{
		*VtxDataPtr++ = V[0];
		*VtxDataPtr++ = V[1];
		*VtxDataPtr++ = V[2];
		*VtxDataPtr++ = V[3];
	}

	inline void PolyVertex()
	{
		++VtxPolyVerts;
	}

	inline void EndPoly()
	{
		*IdxDataPtr++ = IdxCount++;
		*IdxDataPtr++ = IdxCount++;
		*IdxDataPtr++ = IdxCount++;
		for( DWORD i = 3; i < VtxPolyVerts; ++i )
		{
			*IdxDataPtr++ = IdxBase;
			*IdxDataPtr++ = IdxCount - 1;
			*IdxDataPtr++ = IdxCount++;
		}
	}
};
