/*
===========================================================================

openQ4
Copyright (C) 2026 DarkMatter Productions

This file is part of openQ4, licensed under the GNU General Public License
version 3 or later.

===========================================================================
*/

namespace {

constexpr const char *kDefaultPlaybackDef = "{ sequence { } data { } }";
constexpr float kDefaultPlaybackFrameRate = 15.0f;
constexpr float kPlaybackWriteDeltaEpsilon = 0.0625f;
constexpr int kPlaybackRecordGranularity = 60;

float SafeFrameStep( float frameRate ) {
	const float rate = ( frameRate > 0.0f ) ? frameRate : kDefaultPlaybackFrameRate;
	return 1.0f / rate;
}

float ClampPlaybackTime( float localTime, float duration ) {
	if ( localTime <= 0.0f || duration <= 0.0f ) {
		return 0.0f;
	}
	return ( localTime > duration ) ? duration : localTime;
}

template <typename T>
void CopyUniformCubicSpline( idCurve_UniformCubicBSpline<T> &dst, const idCurve_UniformCubicBSpline<T> &src ) {
	dst.Clear();
	dst.SetBoundaryType( src.GetBoundaryType() );
	dst.SetCloseTime( src.GetCloseTime() );

	const int count = src.GetNumValues();
	for ( int i = 0; i < count; ++i ) {
		dst.AddValue( src.GetTime( i ), src.GetValue( i ) );
	}
}

void EvaluateButtonTransitions( const idList<rvButtonState> &buttons, float sampleTime, float prevTime, rvDeclPlaybackData *pbd ) {
	if ( prevTime > sampleTime ) {
		prevTime = sampleTime;
	}

	byte prevMask = 0;
	byte currMask = 0;
	byte lastImpulse = 0;

	const int count = buttons.Num();
	for ( int i = 0; i < count; ++i ) {
		const rvButtonState &entry = buttons[i];
		if ( entry.time <= prevTime ) {
			prevMask = entry.state;
		}
		if ( entry.time <= sampleTime ) {
			currMask = entry.state;
		} else {
			break;
		}
	}

	byte rollingMask = prevMask;
	for ( int i = 0; i < count; ++i ) {
		const rvButtonState &entry = buttons[i];
		if ( entry.time <= prevTime ) {
			continue;
		}
		if ( entry.time > sampleTime ) {
			break;
		}

		const float relativeTime = entry.time - prevTime;
		const byte deltaMask = static_cast<byte>( rollingMask ^ entry.state );
		const byte pressedMask = static_cast<byte>( entry.state & deltaMask );
		const byte releasedMask = static_cast<byte>( rollingMask & deltaMask );

		if ( pressedMask != 0 ) {
			pbd->SetChanged( pressedMask );
			pbd->SetImpulse( 0 );
			pbd->CallCallback( PBCB_BUTTON_DOWN, relativeTime );
		}
		if ( releasedMask != 0 ) {
			pbd->SetChanged( releasedMask );
			pbd->SetImpulse( 0 );
			pbd->CallCallback( PBCB_BUTTON_UP, relativeTime );
		}
		if ( entry.impulse != 0 ) {
			lastImpulse = entry.impulse;
			pbd->SetChanged( 0 );
			pbd->SetImpulse( entry.impulse );
			pbd->CallCallback( PBCB_IMPULSE, relativeTime );
		}

		rollingMask = entry.state;
	}

	pbd->SetButtons( currMask );
	pbd->SetChanged( static_cast<byte>( prevMask ^ currMask ) );
	pbd->SetImpulse( lastImpulse );
}

class rvDeclPlaybackEditImpl final : public rvDeclPlaybackEdit {
public:
	bool Finish( rvDeclPlayback *edit, float desiredDuration ) override {
		return ( edit != NULL ) ? edit->Finish( desiredDuration ) : false;
	}

	void SetOrigin( rvDeclPlayback *edit ) override {
		if ( edit != NULL ) {
			edit->SetOrigin();
		}
	}

	void SetOrigin( rvDeclPlayback *edit, idVec3 &origin ) override {
		if ( edit != NULL ) {
			edit->SetOrigin( origin );
		}
	}

	void Copy( rvDeclPlayback *edit, rvDeclPlayback *copy ) override {
		if ( edit != NULL && copy != NULL ) {
			edit->Copy( copy );
		}
	}

	void PlaybackFinished( void ) override {
	}
};

rvDeclPlaybackEditImpl g_declPlaybackEdit;

} // namespace

rvDeclPlaybackEdit *declPlaybackEdit = &g_declPlaybackEdit;

rvDeclPlayback::rvDeclPlayback( void )
	: flags( 0 ),
	  frameRate( kDefaultPlaybackFrameRate ),
	  duration( 0.0f ),
	  origin( vec3_origin ) {
	bounds.Clear();
}

rvDeclPlayback::~rvDeclPlayback( void ) {
	FreeData();
}

const char *rvDeclPlayback::DefaultDefinition( void ) const {
	return kDefaultPlaybackDef;
}

size_t rvDeclPlayback::Size( void ) const {
	return sizeof( rvDeclPlayback )
		+ buttons.Allocated()
		+ static_cast<size_t>( points.GetNumValues() ) * ( sizeof( idVec3 ) + sizeof( float ) )
		+ static_cast<size_t>( angles.GetNumValues() ) * ( sizeof( idAngles ) + sizeof( float ) );
}

void rvDeclPlayback::FreeData( void ) {
	points.Clear();
	angles.Clear();
	buttons.Clear();
}

void rvDeclPlayback::ParseSample( idLexer *src, idVec3 &pos, idAngles &ang ) {
	if ( src == NULL ) {
		return;
	}

	idToken token;
	while ( src->ReadToken( &token ) ) {
		if ( token == "}" ) {
			break;
		}

		if ( token.Icmp( "pos" ) == 0 ) {
			pos.x = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				break;
			}
			pos.y = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				break;
			}
			pos.z = src->ParseFloat();
			flags |= PBFL_GET_POSITION;
		} else if ( token.Icmp( "ang" ) == 0 ) {
			ang.pitch = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				break;
			}
			ang.yaw = src->ParseFloat();
			ang.roll = 0.0f;
			flags |= PBFL_GET_ANGLES;
		} else if ( token.Icmp( "rotate" ) == 0 ) {
			ang.pitch = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				break;
			}
			ang.yaw = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				break;
			}
			ang.roll = src->ParseFloat();
			flags |= PBFL_GET_ANGLES;
		} else if ( token.Icmp( "down" ) == 0 || token.Icmp( "up" ) == 0 || token.Icmp( "impulse" ) == 0 ) {
			src->ParseInt();
		}
	}
}

bool rvDeclPlayback::ParseSequence( idLexer *src ) {
	if ( src == NULL ) {
		return false;
	}

	if ( !src->ExpectTokenString( "sequence" ) || !src->ExpectTokenString( "{" ) ) {
		return false;
	}

	const char *declName = ( base != NULL ) ? GetName() : "<unnamed>";
	idToken token;
	while ( src->ReadToken( &token ) ) {
		if ( token == "}" ) {
			return true;
		}

		if ( token.Icmp( "destination" ) == 0 ) {
			idStr ignored;
			src->ParseRestOfLine( ignored );
			continue;
		}

		if ( token.Icmp( "origin" ) == 0 ) {
			origin.x = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				return false;
			}
			origin.y = src->ParseFloat();
			if ( !src->ExpectTokenString( "," ) ) {
				return false;
			}
			origin.z = src->ParseFloat();
			continue;
		}

		if ( token.Icmp( "frameRate" ) == 0 ) {
			const float parsedRate = src->ParseFloat();
			frameRate = ( parsedRate > 0.0f ) ? parsedRate : kDefaultPlaybackFrameRate;
			continue;
		}

		src->Error( "Invalid token %s in playback '%s'.", token.c_str(), declName );
		return false;
	}

	return false;
}

bool rvDeclPlayback::ParseData( idLexer *src ) {
	if ( src == NULL || !src->ExpectTokenString( "{" ) ) {
		return false;
	}

	const float step = SafeFrameStep( frameRate );
	float time = 0.0f;
	idVec3 currentPos( vec3_origin );
	idAngles currentAng( ang_zero );

	idToken token;
	while ( src->ReadToken( &token ) ) {
		if ( token == "}" ) {
			duration = time;
			return true;
		}

		if ( token == "{" ) {
			ParseSample( src, currentPos, currentAng );
			points.AddValue( time, currentPos );
			angles.AddValue( time, currentAng );
			time += step;
		}
	}

	return false;
}

void rvDeclPlayback::ParseButton( idLexer *src, byte &button, rvButtonState &state ) {
	byte impulse = 0;
	state.Init( 0.0f, button, 0 );

	if ( src == NULL ) {
		return;
	}

	state.time = src->ParseFloat();

	idToken token;
	while ( src->ReadToken( &token ) ) {
		if ( token == "}" ) {
			break;
		}

		if ( token.Icmp( "down" ) == 0 ) {
			button = static_cast<byte>( button | static_cast<byte>( src->ParseInt() ) );
		} else if ( token.Icmp( "up" ) == 0 ) {
			button = static_cast<byte>( button & ~static_cast<byte>( src->ParseInt() ) );
		} else if ( token.Icmp( "impulse" ) == 0 ) {
			impulse = static_cast<byte>( src->ParseInt() );
		}
	}

	state.state = button;
	state.impulse = impulse;
}

bool rvDeclPlayback::ParseButtons( idLexer *src ) {
	if ( src == NULL || !src->ExpectTokenString( "{" ) ) {
		return false;
	}

	byte runningButtons = 0;
	idToken token;
	while ( src->ReadToken( &token ) ) {
		if ( token == "}" ) {
			return true;
		}

		if ( token == "{" ) {
			rvButtonState state;
			ParseButton( src, runningButtons, state );
			flags |= PBFL_GET_BUTTONS;
			buttons.Append( state );
		}
	}

	return false;
}

bool rvDeclPlayback::Parse( const char *text, const int textLength ) {
	return Parse( text, textLength, false );
}

bool rvDeclPlayback::Parse( const char *text, const int textLength, bool noCaching ) {
	(void)noCaching;

	FreeData();
	flags = 0;
	duration = 0.0f;
	frameRate = kDefaultPlaybackFrameRate;
	origin.Zero();
	bounds.Clear();

	const char *fileName = ( base != NULL ) ? GetFileName() : "<memory>";
	const int lineNum = ( base != NULL ) ? GetLineNum() : 1;

	idLexer src( DECL_LEXER_FLAGS );
	src.LoadMemory( text, textLength, fileName, lineNum );
	if ( !src.SkipUntilString( "{" ) ) {
		return false;
	}

	if ( !ParseSequence( &src ) ) {
		return false;
	}

	idToken token;
	while ( src.ReadToken( &token ) ) {
		if ( token == "}" ) {
			SetOrigin();
			return true;
		}

		if ( token.Icmp( "data" ) == 0 ) {
			if ( !ParseData( &src ) ) {
				return false;
			}
		} else if ( token.Icmp( "buttons" ) == 0 ) {
			if ( !ParseButtons( &src ) ) {
				return false;
			}
		}
	}

	return false;
}

void rvDeclPlayback::WriteSequence( idFile_Memory &f ) {
	f.WriteFloatString( "\tsequence\n\t{\n" );
	f.WriteFloatString( "\t\torigin\t\t%.1f,%.1f,%.1f\n", origin.x, origin.y, origin.z );
	f.WriteFloatString( "\t\tframeRate\t%.1f\n", frameRate );
	f.WriteFloatString( "\t}\n" );
}

void rvDeclPlayback::WriteData( idFile_Memory &f ) {
	const int numPoints = points.GetNumValues();
	const int numAngles = angles.GetNumValues();
	const bool writePos = ( flags & PBFL_GET_POSITION ) != 0;
	const bool writeAng = ( flags & PBFL_GET_ANGLES ) != 0;

	if ( ( numPoints <= 0 && numAngles <= 0 ) || ( !writePos && !writeAng ) ) {
		return;
	}

	const int sampleCount = ( numPoints > numAngles ) ? numPoints : numAngles;
	idVec3 prevPos( vec3_origin );
	idAngles prevAng( ang_zero );

	f.WriteFloatString( "\tdata\n\t{\n" );
	for ( int i = 0; i < sampleCount; ++i ) {
		f.WriteFloatString( "\t\t{ " );

		if ( writePos && i < numPoints ) {
			const idVec3 pos = points.GetValue( i );
			if ( idMath::Fabs( pos.x - prevPos.x ) > kPlaybackWriteDeltaEpsilon ||
				idMath::Fabs( pos.y - prevPos.y ) > kPlaybackWriteDeltaEpsilon ||
				idMath::Fabs( pos.z - prevPos.z ) > kPlaybackWriteDeltaEpsilon ) {
				f.WriteFloatString( "pos %.1f,%.1f,%.1f ", pos.x, pos.y, pos.z );
				prevPos = pos;
			}
		}

		if ( writeAng && i < numAngles ) {
			const idAngles ang = angles.GetValue( i );
			if ( idMath::Fabs( ang.pitch - prevAng.pitch ) > kPlaybackWriteDeltaEpsilon ||
				idMath::Fabs( ang.yaw - prevAng.yaw ) > kPlaybackWriteDeltaEpsilon ||
				idMath::Fabs( ang.roll - prevAng.roll ) > kPlaybackWriteDeltaEpsilon ) {
				if ( ang.roll == 0.0f ) {
					f.WriteFloatString( "ang %.1f,%.1f ", ang.pitch, ang.yaw );
				} else {
					f.WriteFloatString( "rotate %.1f,%.1f,%.1f ", ang.pitch, ang.yaw, ang.roll );
				}
				prevAng = ang;
			}
		}

		f.WriteFloatString( "}\n" );
	}
	f.WriteFloatString( "\t}\n" );
}

void rvDeclPlayback::WriteButtons( idFile_Memory &f ) {
	if ( buttons.Num() <= 0 || ( flags & PBFL_GET_BUTTONS ) == 0 ) {
		return;
	}

	f.WriteFloatString( "\tbuttons\n\t{\n" );
	byte prevMask = 0;
	for ( int i = 0; i < buttons.Num(); ++i ) {
		const rvButtonState &entry = buttons[i];
		const byte deltaMask = static_cast<byte>( prevMask ^ entry.state );
		if ( deltaMask == 0 && entry.impulse == 0 ) {
			continue;
		}

		f.WriteFloatString( "\t\t{ %.3g ", entry.time );
		if ( deltaMask != 0 ) {
			const byte pressed = static_cast<byte>( entry.state & deltaMask );
			const byte released = static_cast<byte>( prevMask & deltaMask );
			if ( pressed != 0 ) {
				f.WriteFloatString( "down %d ", pressed );
			}
			if ( released != 0 ) {
				f.WriteFloatString( "up %d ", released );
			}
			prevMask = entry.state;
		}
		if ( entry.impulse != 0 ) {
			f.WriteFloatString( "impulse %d ", entry.impulse );
		}
		f.WriteFloatString( "}\n" );
	}
	f.WriteFloatString( "\t}\n" );
}

bool rvDeclPlayback::RebuildTextSource( void ) {
	if ( base == NULL ) {
		return false;
	}

	idFile_Memory out;
	out.WriteFloatString( "\nplayback %s\n{\n", GetName() );
	WriteSequence( out );
	WriteData( out );
	WriteButtons( out );
	out.WriteFloatString( "}\n\n" );
	SetText( out.GetDataPtr() );
	return true;
}

void rvDeclPlayback::Copy( rvDeclPlayback *pb ) {
	if ( pb == NULL || pb == this ) {
		return;
	}

	flags = pb->flags & ~PBFL_ED_MASK;
	frameRate = pb->frameRate;
	duration = pb->duration;
	origin = pb->origin;
	bounds = pb->bounds;

	CopyUniformCubicSpline( points, pb->points );
	CopyUniformCubicSpline( angles, pb->angles );
	buttons = pb->buttons;
}

void rvDeclPlayback::SetOrigin( void ) {
	const int count = points.GetNumValues();
	if ( count <= 0 ) {
		return;
	}

	const idVec3 firstPoint = points.GetValue( 0 );
	origin += firstPoint;
	bounds.Clear();

	for ( int i = 0; i < count; ++i ) {
		const idVec3 shifted = points.GetValue( i ) - firstPoint;
		points.SetValue( i, shifted );
		bounds.AddPoint( shifted );
	}
}

void rvDeclPlayback::Start( void ) {
	FreeData();
	flags = 0;
	duration = 0.0f;
	origin.Zero();
	bounds.Clear();

	points.SetGranularity( kPlaybackRecordGranularity );
	angles.SetGranularity( kPlaybackRecordGranularity );
	buttons.SetGranularity( kPlaybackRecordGranularity );
}

bool rvDeclPlayback::Finish( float desiredDuration ) {
	rvDeclPlayback recorded;
	SetOrigin();
	recorded.Copy( this );

	FreeData();
	flags = recorded.flags;
	frameRate = ( recorded.frameRate > 0.0f ) ? recorded.frameRate : kDefaultPlaybackFrameRate;
	origin = recorded.origin;
	bounds.Clear();

	float speed = 1.0f;
	if ( desiredDuration > 0.0f ) {
		duration = desiredDuration;
		speed = ( recorded.duration > 0.0f ) ? ( recorded.duration / desiredDuration ) : 1.0f;
	} else if ( desiredDuration == 0.0f ) {
		duration = 0.0f;
		speed = 0.0f;
	} else {
		duration = recorded.duration;
		speed = 1.0f;
	}

	byte prevMask = 0;
	for ( int i = 0; i < recorded.buttons.Num(); ++i ) {
		const rvButtonState &srcEntry = recorded.buttons[i];
		if ( srcEntry.state != prevMask || srcEntry.impulse != 0 ) {
			rvButtonState rescaled = srcEntry;
			rescaled.time = ( speed > 0.0f ) ? ( srcEntry.time / speed ) : 0.0f;
			buttons.Append( rescaled );
			prevMask = srcEntry.state;
		}
	}

	const int posAndAnglesMask = static_cast<int>( PBFL_GET_POSITION ) | static_cast<int>( PBFL_GET_ANGLES );
	const float step = SafeFrameStep( frameRate );
	if ( recorded.duration <= 0.0f || speed <= 0.0f || step <= 0.0f ) {
		rvDeclPlaybackData sample;
		sample.Init();
		recorded.GetCurrentData( posAndAnglesMask, 0.0f, 0.0f, &sample );
		const idVec3 relPos = sample.GetPosition() - origin;
		points.AddValue( 0.0f, relPos );
		angles.AddValue( 0.0f, sample.GetAngles() );
		bounds.AddPoint( relPos );
	} else {
		float sourceTime = 0.0f;
		float outputTime = 0.0f;
		while ( sourceTime <= recorded.duration ) {
			rvDeclPlaybackData sample;
			sample.Init();
			recorded.GetCurrentData( posAndAnglesMask, sourceTime, 0.0f, &sample );
			const idVec3 relPos = sample.GetPosition() - origin;
			points.AddValue( outputTime, relPos );
			angles.AddValue( outputTime, sample.GetAngles() );
			bounds.AddPoint( relPos );

			sourceTime += speed * step;
			outputTime += step;
		}
	}

	if ( declPlaybackEdit != NULL ) {
		declPlaybackEdit->PlaybackFinished();
	}

	return true;
}

bool rvDeclPlayback::SetCurrentData( float localTime, int control, rvDeclPlaybackData *pbd ) {
	if ( pbd == NULL ) {
		return false;
	}

	if ( ( control & PBFL_GET_POSITION ) != 0 ) {
		const int count = points.GetNumValues();
		if ( count > 0 && points.GetTime( count - 1 ) == localTime ) {
			points.SetValue( count - 1, pbd->GetPosition() );
		} else {
			points.AddValue( localTime, pbd->GetPosition() );
		}
		flags |= PBFL_GET_POSITION;
	}
	if ( ( control & PBFL_GET_ANGLES ) != 0 ) {
		const int count = angles.GetNumValues();
		if ( count > 0 && angles.GetTime( count - 1 ) == localTime ) {
			angles.SetValue( count - 1, pbd->GetAngles() );
		} else {
			angles.AddValue( localTime, pbd->GetAngles() );
		}
		flags |= PBFL_GET_ANGLES;
	}
	if ( ( control & PBFL_GET_BUTTONS ) != 0 ) {
		rvButtonState entry;
		entry.Init( localTime, pbd->GetButtons(), pbd->GetImpulse() );
		flags |= PBFL_GET_BUTTONS;
		buttons.Append( entry );
	}

	if ( localTime > duration ) {
		duration = localTime;
	}

	return true;
}

bool rvDeclPlayback::GetCurrentOffset( float localTime, idVec3 &pos ) const {
	const bool expired = ( localTime >= duration );
	pos.Zero();

	if ( ( flags & PBFL_GET_POSITION ) == 0 || points.GetNumValues() <= 0 ) {
		return expired;
	}

	pos = points.GetCurrentValue( ClampPlaybackTime( localTime, duration ) );
	return expired;
}

bool rvDeclPlayback::GetCurrentAngles( float localTime, idAngles &ang ) const {
	const bool expired = ( localTime >= duration );
	ang.Zero();

	if ( ( flags & PBFL_GET_ANGLES ) == 0 || angles.GetNumValues() <= 0 ) {
		return expired;
	}

	ang = angles.GetCurrentValue( ClampPlaybackTime( localTime, duration ) );
	return expired;
}

bool rvDeclPlayback::GetCurrentData( int control, float localTime, float lastTime, rvDeclPlaybackData *pbd ) const {
	const bool expired = ( localTime >= duration );
	if ( pbd == NULL ) {
		return expired;
	}

	const float sampleTime = ClampPlaybackTime( localTime, duration );
	const float prevTime = ClampPlaybackTime( lastTime, duration );

	const bool hasPos = ( flags & PBFL_GET_POSITION ) != 0 && points.GetNumValues() > 0;
	const bool hasAng = ( flags & PBFL_GET_ANGLES ) != 0 && angles.GetNumValues() > 0;

	idVec3 sampledOffset( vec3_origin );
	idVec3 sampledVelocity( vec3_origin );
	idVec3 sampledAccel( vec3_origin );
	bool haveOffset = false;
	bool haveVelocity = false;

	if ( hasPos ) {
		const int needVelocityMask =
			static_cast<int>( PBFL_GET_VELOCITY ) |
			static_cast<int>( PBFL_GET_ACCELERATION ) |
			static_cast<int>( PBFL_GET_ANGLES_FROM_VEL );
		const int needOffsetMask = static_cast<int>( PBFL_GET_POSITION ) | needVelocityMask;
		if ( ( control & needOffsetMask ) != 0 ) {
			sampledOffset = points.GetCurrentValue( sampleTime );
			haveOffset = true;
		}
		if ( ( control & needVelocityMask ) != 0 ) {
			sampledVelocity = points.GetCurrentFirstDerivative( sampleTime );
			haveVelocity = true;
		}
		if ( ( control & PBFL_GET_ACCELERATION ) != 0 ) {
			sampledAccel = points.GetCurrentSecondDerivative( sampleTime );
		}
	}

	if ( ( control & PBFL_GET_POSITION ) != 0 ) {
		pbd->SetPosition( haveOffset ? ( origin + sampledOffset ) : vec3_origin );
	}
	pbd->SetVelocity( ( ( control & PBFL_GET_VELOCITY ) != 0 && haveVelocity ) ? sampledVelocity : vec3_origin );
	pbd->SetAcceleration( ( ( control & PBFL_GET_ACCELERATION ) != 0 && hasPos ) ? sampledAccel : vec3_origin );

	idAngles sampledAngles( ang_zero );
	bool haveAngles = false;
	if ( ( control & PBFL_GET_ANGLES ) != 0 && hasAng ) {
		sampledAngles = angles.GetCurrentValue( sampleTime );
		haveAngles = true;
	}
	if ( !haveAngles && ( control & PBFL_GET_ANGLES_FROM_VEL ) != 0 && haveVelocity && sampledVelocity != vec3_origin ) {
		sampledAngles = sampledVelocity.ToAngles();
		haveAngles = true;
	}
	pbd->SetAngles( haveAngles ? sampledAngles : ang_zero );

	if ( ( control & PBFL_GET_BUTTONS ) != 0 && buttons.Num() > 0 ) {
		EvaluateButtonTransitions( buttons, sampleTime, prevTime, pbd );
	} else {
		pbd->SetButtons( 0 );
		pbd->SetChanged( 0 );
		pbd->SetImpulse( 0 );
	}

	return expired;
}

bool rvDeclPlayback::Validate( const char *psText, int iTextLength, idStr &strReportTo ) const {
	(void)strReportTo;

	idDecl *decl = declManager->AllocateDecl( DECL_PLAYBACK );
	const bool valid = DeclManager_ValidateParsedDecl( decl, DECL_PLAYBACK, decl != NULL && decl->Parse( psText, iTextLength, false ) );
	if ( decl != NULL ) {
		decl->FreeData();
	}
	DeclManager_FreeAllocatedDecl( decl );
	return valid;
}
