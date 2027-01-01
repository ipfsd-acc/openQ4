// BSP_Envelopes.cpp
//




#include "../idlib/precompiled.h"
#if defined(_MSC_VER)
#pragma hdrstop
#endif

#include "BSE_Envelope.h"

/*
==========================
rvEnvParms::GetMinMax
==========================
*/
bool rvEnvParms::GetMinMax(float& min, float& max)
{
	bool result = false; // al

	if (mTable)
	{
		min = mTable->GetMinValue();
		result = true;
		max = mTable->GetMaxValue();
	}
	else
	{
		min = 0.0;
		max = 0.0;
		result = false;
	}
	return result;
}

/*
==========================
rvEnvParms::Init
==========================
*/
void rvEnvParms::Init(void)
{
	mTable = 0;
	mIsCount = 1;
	mFastLookUp = 0;
	mEnvOffset.z = 0.0;
	mEnvOffset.y = 0.0;
	mEnvOffset.x = 0.0;
	mRate.x = 1.0;
	mRate.y = 1.0;
	mRate.z = 1.0;
}

/*
==========================
rvEnvParms::Compare
==========================
*/
bool rvEnvParms::Compare(const rvEnvParms& comp) const
{
	return this->mTable == comp.mTable
		&& this->mIsCount == comp.mIsCount
		&& this->mRate.x == comp.mRate.x
		&& this->mRate.y == comp.mRate.y
		&& this->mRate.z == comp.mRate.z
		&& this->mEnvOffset.x == comp.mEnvOffset.x
		&& this->mEnvOffset.y == comp.mEnvOffset.y
		&& this->mEnvOffset.z == comp.mEnvOffset.z;
}

/*
==========================
rvEnvParms::operator=
==========================
*/
void rvEnvParms::operator=(const rvEnvParms& copy)
{
	if (this == &copy) {
		return;
	}

	mTable = copy.mTable;
	mIsCount = copy.mIsCount;
	mStatic = copy.mStatic;
	mFastLookUp = copy.mFastLookUp;
	mEnvOffset = copy.mEnvOffset;
	mRate = copy.mRate;
}

void rvEnvParms::CalcRate(float* rate, float duration, int count)
{
	if (!rate || count <= 0) {
		return;
	}

	const float safeDuration = Max(0.002f, duration);
	for (int i = 0; i < count; ++i) {
		rate[i] = mIsCount ? (rate[i] / safeDuration) : rate[i];
	}
}

void rvEnvParms::Evaluate3(const float time, const float* start, const float* rate, const float* end, float* dest)
{
	if (!start || !rate || !end || !dest) {
		return;
	}

	if (mTable) {
		const float tx = rate[0] * time + mEnvOffset.x;
		const float ty = rate[1] * time + mEnvOffset.y;
		const float tz = rate[2] * time + mEnvOffset.z;

		const float vx = mTable->TableLookup(tx);
		const float vy = mTable->TableLookup(ty);
		const float vz = mTable->TableLookup(tz);

		dest[0] = (end[0] - start[0]) * vx + start[0];
		dest[1] = (end[1] - start[1]) * vy + start[1];
		dest[2] = (end[2] - start[2]) * vz + start[2];
	}
	else {
		dest[0] = start[0];
		dest[1] = start[1];
		dest[2] = start[2];
	}
}

void rvEnvParms::Finalize(void)
{
	bool v1; // zf

	v1 = this->mTable == 0;
	this->mFastLookUp = 0;
	if (!v1)
		this->mFastLookUp = this->mRate.y == this->mRate.x
		&& this->mRate.z == this->mRate.x
		&& this->mEnvOffset.y == this->mEnvOffset.x
		&& this->mEnvOffset.z == this->mEnvOffset.x;
}

void rvEnvParms1Particle::Init(const rvEnvParms& copy, float duration) {
	mStart = 0.0f;
	mEnd = 0.0f;
}

void rvEnvParms2Particle::Init(const rvEnvParms& copy, float duration) {
	mStart.Zero();
	mEnd.Zero();
}

void rvEnvParms3Particle::Init(const rvEnvParms& copy, float duration) {
	mStart.Zero();
	mEnd.Zero();
}

void rvEnvParms3Particle::Rotate(const rvAngles& angles)
{
	this->mStart.x = angles.pitch + this->mStart.x;
	this->mStart.y = angles.yaw + this->mStart.y;
	this->mStart.z = angles.roll + this->mStart.z;
	this->mEnd.x = angles.pitch + this->mEnd.x;
	this->mEnd.y = this->mEnd.y + angles.yaw;
	this->mEnd.z = angles.roll + this->mEnd.z;
}

void rvEnvParms::SetDefaultType()
{
	if (!this->mTable)
	{
		this->mTable = (const idDeclTable*)declManager->FindType(
			DECL_TABLE,
			"linear",
			1);
		this->mIsCount = 1;
		Finalize();
	}
}
