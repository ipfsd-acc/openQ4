/*
===========================================================================

openQ4
Copyright (C) 2026 DarkMatter Productions

This file is part of openQ4, licensed under the GNU General Public License
version 3 or later.

===========================================================================
*/

#include "../imagetools/ImageTools.h"

#include <unordered_map>

static idCVar mat_useHitMaterials( "mat_useHitMaterials", "1", CVAR_SYSTEM | CVAR_BOOL, "use cached .hit material type maps when available" );
static idCVar mat_writeHitMaterials( "mat_writeHitMaterials", "0", CVAR_SYSTEM | CVAR_BOOL, "write generated .hit material type maps to fs_savepath" );

namespace {

constexpr const char *kDefaultMatTypeDef = "{ description \"<DEFAULTED>\" rgb 0,0,0 }";
constexpr const char *kHitCacheExtension = ".hit";
constexpr byte kOpaqueAlpha = 255;

uint32_t PackTintRGBA( const byte rgba[4] ) {
	return static_cast<uint32_t>( rgba[0] )
		| ( static_cast<uint32_t>( rgba[1] ) << 8 )
		| ( static_cast<uint32_t>( rgba[2] ) << 16 )
		| ( static_cast<uint32_t>( rgba[3] ) << 24 );
}

uint32_t ReadDeclTint( const rvDeclMatType *matType ) {
	return static_cast<uint32_t>( matType->GetTint() );
}

int SquaredRgbDistance( uint32_t lhs, uint32_t rhs ) {
	const int dr = static_cast<int>( lhs & 0xFFu ) - static_cast<int>( rhs & 0xFFu );
	const int dg = static_cast<int>( ( lhs >> 8 ) & 0xFFu ) - static_cast<int>( ( rhs >> 8 ) & 0xFFu );
	const int db = static_cast<int>( ( lhs >> 16 ) & 0xFFu ) - static_cast<int>( ( rhs >> 16 ) & 0xFFu );
	return dr * dr + dg * dg + db * db;
}

byte ClampChannel( int channel ) {
	return static_cast<byte>( idMath::ClampInt( 0, 255, channel ) );
}

const rvDeclMatType *MatchMaterialTypeByTint( uint32_t packedTint ) {
	const int declCount = declManager->GetNumDecls( DECL_MATERIALTYPE );
	const rvDeclMatType *closest = NULL;
	int closestDist = idMath::INT_MAX;

	for ( int i = 0; i < declCount; ++i ) {
		const rvDeclMatType *candidate = declManager->MaterialTypeByIndex( i, true );
		if ( candidate == NULL ) {
			continue;
		}

		const uint32_t candidateTint = ReadDeclTint( candidate );
		if ( candidateTint == packedTint ) {
			return candidate;
		}

		const int dist = SquaredRgbDistance( packedTint, candidateTint );
		if ( dist < closestDist ) {
			closestDist = dist;
			closest = candidate;
		}
	}

	return closest;
}

byte *LoadHitMaterialCache( const idStr &imagePath, int &outWidth, int &outHeight ) {
	idStr cachePath = imagePath;
	cachePath.SetFileExtension( kHitCacheExtension );

	idFile *file = fileSystem->OpenFileRead( cachePath.c_str() );
	if ( file == NULL ) {
		return NULL;
	}

	const int fileLength = file->Length();
	int cachedHeight = 0;
	int cachedWidth = 0;
	const bool readHeader =
		file->Read( &cachedHeight, sizeof( cachedHeight ) ) == static_cast<int>( sizeof( cachedHeight ) ) &&
		file->Read( &cachedWidth, sizeof( cachedWidth ) ) == static_cast<int>( sizeof( cachedWidth ) );

	cachedHeight = LittleLong( cachedHeight );
	cachedWidth = LittleLong( cachedWidth );

	if ( !readHeader || cachedWidth <= 0 || cachedHeight <= 0 || cachedWidth > idMath::INT_MAX / cachedHeight ) {
		fileSystem->CloseFile( file );
		return NULL;
	}

	if ( cachedWidth <= idMath::INT_MAX / cachedHeight ) {
		const int pixelCount = cachedWidth * cachedHeight;
		if ( fileLength >= 8 && pixelCount <= fileLength - 8 ) {
			byte *buffer = static_cast<byte *>( Mem_Alloc( pixelCount ) );
			const int bytesRead = file->Read( buffer, pixelCount );
			fileSystem->CloseFile( file );

			if ( bytesRead == pixelCount ) {
				outWidth = cachedWidth;
				outHeight = cachedHeight;
				return buffer;
			}

			Mem_Free( buffer );
			return NULL;
		}
	}

	fileSystem->CloseFile( file );
	return NULL;
}

void WriteHitMaterialCache( const idStr &imagePath, int width, int height, const byte *array ) {
	if ( array == NULL || width <= 0 || height <= 0 || width > idMath::INT_MAX / height ) {
		return;
	}

	idStr cachePath = imagePath;
	cachePath.SetFileExtension( kHitCacheExtension );

	idFile *file = fileSystem->OpenFileWrite( cachePath.c_str(), "fs_savepath" );
	if ( file == NULL ) {
		return;
	}

	const int storedHeight = LittleLong( height );
	const int storedWidth = LittleLong( width );
	file->Write( &storedHeight, sizeof( storedHeight ) );
	file->Write( &storedWidth, sizeof( storedWidth ) );
	file->Write( array, width * height );
	fileSystem->CloseFile( file );
}

} // namespace

byte *MT_GetMaterialTypeArray( idStr image, int &width, int &height ) {
	width = 0;
	height = 0;

	if ( image.IsEmpty() ) {
		return NULL;
	}

	if ( mat_useHitMaterials.GetBool() ) {
		byte *cached = LoadHitMaterialCache( image, width, height );
		if ( cached != NULL ) {
			return cached;
		}
	}

	byte *rgbaPixels = NULL;
	int loadedWidth = 0;
	int loadedHeight = 0;
	R_LoadImage( image.c_str(), &rgbaPixels, &loadedWidth, &loadedHeight, NULL, false );
	if ( rgbaPixels == NULL || loadedWidth <= 0 || loadedHeight <= 0 || loadedWidth > idMath::INT_MAX / loadedHeight ) {
		if ( rgbaPixels != NULL ) {
			R_StaticFree( rgbaPixels );
		}
		common->Warning( "Failed to load hit material image %s", image.c_str() );
		return NULL;
	}

	const int pixelCount = loadedWidth * loadedHeight;
	byte *indices = static_cast<byte *>( Mem_Alloc( pixelCount ) );

	// Hit maps repeat a small palette of material tints, so memoize lookups per
	// distinct RGBA value instead of scanning declarations for every pixel.
	std::unordered_map<uint32_t, byte> resolvedByTint;
	for ( int i = 0; i < pixelCount; ++i ) {
		const uint32_t tint = PackTintRGBA( rgbaPixels + static_cast<size_t>( i ) * 4u );
		const auto it = resolvedByTint.find( tint );
		if ( it != resolvedByTint.end() ) {
			indices[i] = it->second;
			continue;
		}

		const rvDeclMatType *matType = MatchMaterialTypeByTint( tint );
		const byte typeIndex = ( matType != NULL ) ? static_cast<byte>( matType->Index() ) : 0u;
		resolvedByTint.emplace( tint, typeIndex );
		indices[i] = typeIndex;
	}

	R_StaticFree( rgbaPixels );

	width = loadedWidth;
	height = loadedHeight;

	if ( mat_writeHitMaterials.GetBool() ) {
		WriteHitMaterialCache( image, width, height, indices );
	}

	return indices;
}

const char *rvDeclMatType::DefaultDefinition( void ) const {
	return kDefaultMatTypeDef;
}

bool rvDeclMatType::Parse( const char *text, const int textLength ) {
	return Parse( text, textLength, false );
}

bool rvDeclMatType::Parse( const char *text, const int textLength, bool noCaching ) {
	(void)noCaching;

	FreeData();

	const char *fileName = ( base != NULL ) ? GetFileName() : "<memory>";
	const int lineNum = ( base != NULL ) ? GetLineNum() : 1;

	idLexer src( DECL_LEXER_FLAGS );
	src.LoadMemory( text, textLength, fileName, lineNum );
	if ( !src.SkipUntilString( "{" ) ) {
		return false;
	}

	idToken token;
	while ( src.ReadToken( &token ) ) {
		if ( token == "}" ) {
			return true;
		}

		if ( token.Icmp( "description" ) == 0 ) {
			if ( !src.ReadToken( &token ) ) {
				return false;
			}
			mDescription = token;
			continue;
		}

		if ( token.Icmp( "rgb" ) == 0 ) {
			const int r = src.ParseInt();
			if ( !src.ExpectTokenString( "," ) ) {
				return false;
			}
			const int g = src.ParseInt();
			if ( !src.ExpectTokenString( "," ) ) {
				return false;
			}
			const int b = src.ParseInt();

			mTint[0] = ClampChannel( r );
			mTint[1] = ClampChannel( g );
			mTint[2] = ClampChannel( b );
			mTint[3] = kOpaqueAlpha;
		}
	}

	return false;
}

void rvDeclMatType::FreeData( void ) {
	mDescription.Clear();
	memset( mTint, 0, sizeof( mTint ) );
}

size_t rvDeclMatType::Size( void ) const {
	return sizeof( rvDeclMatType ) + mDescription.Allocated();
}

bool rvDeclMatType::Validate( const char *psText, int iTextLength, idStr &strReportTo ) const {
	(void)strReportTo;

	idDecl *decl = declManager->AllocateDecl( DECL_MATERIALTYPE );
	const bool valid = DeclManager_ValidateParsedDecl( decl, DECL_MATERIALTYPE, decl != NULL && decl->Parse( psText, iTextLength, false ) );
	if ( decl != NULL ) {
		decl->FreeData();
	}
	DeclManager_FreeAllocatedDecl( decl );
	return valid;
}
