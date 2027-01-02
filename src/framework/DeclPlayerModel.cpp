/*
===========================================================================

openQ4
Copyright (C) 2026 DarkMatter Productions

This file is part of openQ4, licensed under the GNU General Public License
version 3 or later.

===========================================================================
*/

namespace {

constexpr const char *kDefaultPlayerModelDef =
	"{\n"
	"\t\"model\"\t\"model_player_marine\"\n"
	"\t\"def_head\"\t\"char_marinehead_kane2_client\"\n"
	"}";

int g_playerModelPrecacheSuppressCount = 0;

void CacheMediaForPlayerModel( const rvDeclPlayerModel *decl ) {
	if ( decl == NULL || game == NULL ) {
		return;
	}

	idDict media;
	media.Set( "model", decl->model.c_str() );
	media.Set( "def_head", decl->head.c_str() );
	media.Set( "def_head_ui", decl->uiHead.c_str() );
	media.Set( "skin", decl->skin.c_str() );
	media.SetDefaults( &decl->sounds );
	game->CacheDictionaryMedia( &media );
}

} // namespace

idSuppressPlayerModelMediaCaching::idSuppressPlayerModelMediaCaching() {
	++g_playerModelPrecacheSuppressCount;
}

idSuppressPlayerModelMediaCaching::~idSuppressPlayerModelMediaCaching() {
	if ( g_playerModelPrecacheSuppressCount > 0 ) {
		--g_playerModelPrecacheSuppressCount;
	}
}

void DeclPlayerModel_CacheMediaForDecl( const rvDeclPlayerModel *decl ) {
	CacheMediaForPlayerModel( decl );
}

rvDeclPlayerModel::rvDeclPlayerModel() {
	FreeData();
}

size_t rvDeclPlayerModel::Size( void ) const {
	return sizeof( rvDeclPlayerModel )
		+ model.Allocated()
		+ head.Allocated()
		+ uiHead.Allocated()
		+ team.Allocated()
		+ skin.Allocated()
		+ description.Allocated()
		+ sounds.Allocated();
}

const char *rvDeclPlayerModel::DefaultDefinition( void ) const {
	return kDefaultPlayerModelDef;
}

bool rvDeclPlayerModel::Parse( const char *text, const int textLength ) {
	return Parse( text, textLength, false );
}

bool rvDeclPlayerModel::Parse( const char *text, const int textLength, bool noCaching ) {
	FreeData();

	const char *fileName = ( base != NULL ) ? GetFileName() : "<memory>";
	const int lineNum = ( base != NULL ) ? GetLineNum() : 1;
	const char *declName = ( base != NULL ) ? GetName() : "<unnamed>";

	idLexer src( DECL_LEXER_FLAGS );
	src.LoadMemory( text, textLength, fileName, lineNum );
	if ( !src.SkipUntilString( "{" ) ) {
		if ( base != NULL ) {
			MakeDefault();
		}
		return false;
	}

	idToken key;
	idToken value;
	while ( src.ReadToken( &key ) ) {
		if ( key == "}" ) {
			break;
		}

		if ( key.type != TT_STRING ) {
			src.Warning( "Expected quoted string, but found '%s'", key.c_str() );
			if ( base != NULL ) {
				MakeDefault();
			}
			return false;
		}

		if ( key.Icmp( "head_offset" ) == 0 ) {
			src.Parse1DMatrix( 3, headOffset.ToFloatPtr() );
			continue;
		}

		if ( !src.ReadToken( &value ) ) {
			src.Warning( "Unexpected end of file" );
			if ( base != NULL ) {
				MakeDefault();
			}
			return false;
		}

		if ( key.Icmp( "model" ) == 0 ) {
			model = value;
		} else if ( key.Icmp( "def_head" ) == 0 ) {
			head = value;
		} else if ( key.Icmp( "def_head_ui" ) == 0 ) {
			uiHead = value;
		} else if ( key.Icmp( "skin" ) == 0 ) {
			skin = value;
		} else if ( key.Icmp( "team" ) == 0 ) {
			team = value;
		} else if ( key.Icmp( "description" ) == 0 ) {
			description = value;
		} else if ( key.Icmpn( "snd_", 4 ) == 0 ) {
			sounds.Set( key.c_str(), value.c_str() );
		}
	}

	if ( model.IsEmpty() ) {
		src.Warning( "playerModel decl '%s' without model declaration", declName );
		if ( base != NULL ) {
			MakeDefault();
		}
	}

	if ( !noCaching && g_playerModelPrecacheSuppressCount == 0 ) {
		CacheMediaForPlayerModel( this );
	}

	return true;
}

void rvDeclPlayerModel::FreeData( void ) {
	model.Clear();
	head.Clear();
	headOffset.Zero();
	uiHead.Clear();
	team.Clear();
	skin.Clear();
	description.Clear();
	sounds.Clear();
}

void rvDeclPlayerModel::Print( void ) const {
	common->Printf( "model = %s\n", model.c_str() );
	common->Printf( "head = %s\n", head.c_str() );
	common->Printf( "ui head = %s\n", uiHead.c_str() );
	common->Printf( "skin = %s\n", skin.c_str() );
	common->Printf( "team = %s\n", team.c_str() );
	common->Printf( "description = %s\n", description.c_str() );
	common->Printf( "sounds (count) = %d\n", sounds.GetNumKeyVals() );
}

bool rvDeclPlayerModel::Validate( const char *psText, int iTextLength, idStr &strReportTo ) const {
	(void)strReportTo;

	idDecl *decl = declManager->AllocateDecl( DECL_PLAYER_MODEL );
	const bool valid = DeclManager_ValidateParsedDecl( decl, DECL_PLAYER_MODEL, decl != NULL && decl->Parse( psText, iTextLength, false ) );
	if ( decl != NULL ) {
		decl->FreeData();
	}
	DeclManager_FreeAllocatedDecl( decl );
	return valid;
}
