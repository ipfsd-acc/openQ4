/*
===========================================================================

openQ4
Copyright (C) 2026 DarkMatter Productions

This file is part of openQ4, licensed under the GNU General Public License
version 3 or later.

===========================================================================
*/

namespace {

constexpr const char *kDefaultLipSyncDef = "{ description \"<DEFAULTED>\" }";
constexpr const char *kDefaultLipSyncHMM = "male";

class rvDeclLipSyncEditImpl final : public rvDeclLipSyncEdit {
public:
	void SetLipSyncDescription( rvDeclLipSync *edit, const char *desc ) override {
		if ( edit != NULL ) {
			edit->SetDescription( desc != NULL ? desc : "" );
		}
	}

	void SetLipSyncTranscribeText( rvDeclLipSync *edit, const char *text ) override {
		if ( edit != NULL ) {
			edit->SetTranscribeText( text != NULL ? text : "" );
		}
	}

	void SetLipSyncData( rvDeclLipSync *edit, const char *lsd, const char *lang ) override {
		if ( edit != NULL ) {
			edit->SetLipSyncData( lsd, lang );
		}
	}
};

rvDeclLipSyncEditImpl g_declLipSyncEdit;

} // namespace

rvDeclLipSyncEdit *declLipSyncEdit = &g_declLipSyncEdit;

void rvDeclLipSync::SetLipSyncData( const char *lsd, const char *lang ) {
	if ( lsd == NULL || lang == NULL || lang[0] == '\0' ) {
		return;
	}

	if ( strchr( lsd, '%' ) != NULL ) {
		const char *declName = ( base != NULL ) ? GetName() : "<unnamed>";
		common->Warning( "SetLipSyncData: language %s for lipsync '%s' has invalid character %% in it", lang, declName );
		return;
	}

	mLipSyncData.Set( lang, lsd );
}

size_t rvDeclLipSync::Size( void ) const {
	return sizeof( rvDeclLipSync )
		+ mDescription.Allocated()
		+ mTranscribeText.Allocated()
		+ mHMM.Allocated()
		+ mLipSyncData.Allocated();
}

const char *rvDeclLipSync::DefaultDefinition( void ) const {
	return kDefaultLipSyncDef;
}

bool rvDeclLipSync::Parse( const char *text, const int textLength ) {
	return Parse( text, textLength, false );
}

bool rvDeclLipSync::Parse( const char *text, const int textLength, bool noCaching ) {
	(void)noCaching;

	mLipSyncData.Clear();
	mDescription.Clear();
	mTranscribeText.Clear();
	mHMM = kDefaultLipSyncHMM;

	const char *fileName = ( base != NULL ) ? GetFileName() : "<memory>";
	const int lineNum = ( base != NULL ) ? GetLineNum() : 1;

	idLexer src( DECL_LEXER_FLAGS );
	src.LoadMemory( text, textLength, fileName, lineNum );
	if ( !src.SkipUntilString( "{" ) ) {
		return false;
	}

	idToken token;
	idToken langToken;
	while ( src.ReadToken( &token ) ) {
		if ( token == "}" ) {
			return true;
		}

		if ( token.Icmp( "description" ) == 0 ) {
			if ( !src.ReadToken( &token ) ) {
				return false;
			}
			mDescription = token;
		} else if ( token.Icmp( "text" ) == 0 ) {
			if ( !src.ReadToken( &token ) ) {
				return false;
			}
			mTranscribeText = token;
		} else if ( token.Icmp( "hmm" ) == 0 ) {
			if ( !src.ReadToken( &token ) ) {
				return false;
			}
			mHMM = token;
		} else if ( token.Icmp( "visemes" ) == 0 ) {
			if ( !src.ReadToken( &langToken ) || !src.ReadToken( &token ) ) {
				return false;
			}
			SetLipSyncData( token.c_str(), langToken.c_str() );
		}
	}

	return false;
}

void rvDeclLipSync::FreeData( void ) {
	mDescription.Clear();
	mTranscribeText.Clear();
	mHMM.Clear();
	mLipSyncData.Clear();
}

bool rvDeclLipSync::RebuildTextSource( void ) {
	if ( base == NULL ) {
		return false;
	}

	idFile_Memory out;
	out.WriteFloatString( "\r\nlipSync %s\r\n{\r\n", GetName() );
	if ( !mDescription.IsEmpty() ) {
		out.WriteFloatString( "\tdescription\t\"%s\"\r\n", mDescription.c_str() );
	}
	if ( !mTranscribeText.IsEmpty() ) {
		out.WriteFloatString( "\ttext\t\t\"%s\"\r\n", mTranscribeText.c_str() );
	}
	if ( !mHMM.IsEmpty() && mHMM.Icmp( kDefaultLipSyncHMM ) != 0 ) {
		out.WriteFloatString( "\thmm\t\t\"%s\"\r\n", mHMM.c_str() );
	}

	const int count = mLipSyncData.GetNumKeyVals();
	for ( int i = 0; i < count; ++i ) {
		const idKeyValue *entry = mLipSyncData.GetKeyVal( i );
		if ( entry != NULL ) {
			out.WriteFloatString( "\tvisemes\t\"%s\"\t\"%s\"\r\n", entry->GetKey().c_str(), entry->GetValue().c_str() );
		}
	}

	out.WriteFloatString( "}\r\n\r\n" );
	SetText( out.GetDataPtr() );
	return true;
}

bool rvDeclLipSync::Validate( const char *psText, int iTextLength, idStr &strReportTo ) const {
	(void)strReportTo;

	idDecl *decl = declManager->AllocateDecl( DECL_LIPSYNC );
	const bool valid = DeclManager_ValidateParsedDecl( decl, DECL_LIPSYNC, decl != NULL && decl->Parse( psText, iTextLength, false ) );
	if ( decl != NULL ) {
		decl->FreeData();
	}
	DeclManager_FreeAllocatedDecl( decl );
	return valid;
}
