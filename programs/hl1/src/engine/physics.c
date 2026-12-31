/*
physics.c - how entities move, fall, push and think
Adapted from Xash3D FWGS, engine/server/sv_phys.c
Copyright (C) 2007 Uncle Mike

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

Changes for the MPC-2350:
- Pushers check whether an entity is near before they test it for being stuck.
  Both checks only skip the entity, so the result is the same.
- The list of pushed entities is bounded.
- Pushers go through a list of what can be pushed, made once in a step. An entity
  that becomes pushable in that step is found in the next one.
- Left out: movement hooks for the game, extended pusher physics, compound
  entities, group masks and error messages.
*/
#include "server.h"
#include "../platform/plat.h"
#define YAW 1
#define MOVE_NORMAL TRACE_NORMAL
enum { MAX_CLIP_PLANES = 5, MAX_PUSHED = 256, GRAVITY = 800 };

typedef struct { edict_t *ent; vec3_t origin, angles; int fixangle; } Pushed;
static Pushed pushed[MAX_PUSHED];

static const vec3_t current_table[] = {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

void SV_CheckVelocity( edict_t *ent )
{
	float	wishspd;
	float	maxspd;

	// bound velocity
	for( int i = 0; i < 3; i++ )
	{
		if( IS_NAN( ent->v.velocity[i] ))
		{
			ent->v.velocity[i] = 0.0f;
		}

		if( IS_NAN( ent->v.origin[i] ))
		{
			ent->v.origin[i] = 0.0f;
		}
	}

	wishspd = DotProduct( ent->v.velocity, ent->v.velocity );
	maxspd = MAX_VELOCITY * MAX_VELOCITY * 1.73f; // half-diagonal

	if( wishspd > maxspd )
	{
		wishspd = sqrtf( wishspd );
		wishspd = MAX_VELOCITY / wishspd;
		VectorScale( ent->v.velocity, wishspd, ent->v.velocity );
	}
}

void SV_UpdateBaseVelocity( edict_t *ent )
{
	if( !FBitSet( ent->v.flags, FL_ONGROUND ))
		return;

	const edict_t *groundentity = ent->v.groundentity;

	if( !valid_edict( groundentity ) || !FBitSet( groundentity->v.flags, FL_CONVEYOR ))
		return;

	if( FBitSet( ent->v.flags, FL_BASEVELOCITY ))
		VectorMA( ent->v.basevelocity, groundentity->v.speed, groundentity->v.movedir, ent->v.basevelocity );
	else
		VectorScale( groundentity->v.movedir, groundentity->v.speed, ent->v.basevelocity );

	ent->v.flags |= FL_BASEVELOCITY;
}

static int SV_TestEntityPosition( edict_t *ent, edict_t *blocker )
{
	if( FBitSet( ent->v.flags, FL_CLIENT|FL_FAKECLIENT ))
	{
		// to avoid falling through tracktrain update client mins\maxs here
		int hull = FBitSet( ent->v.flags, FL_DUCKING ) ? 1 : 0;
		set_size( ent, trace_hull( 0, hull )->mins, trace_hull( 0, hull )->maxs, true );
	}

	int monsterClip = FBitSet( ent->v.flags, FL_MONSTERCLIP );
	trace_t trace = SV_Move( ent->v.origin, ent->v.mins, ent->v.maxs, ent->v.origin, MOVE_NORMAL, ent, monsterClip );

	if( valid_edict( blocker ) && valid_edict( trace.ent ))
	{
		if( trace.ent->v.movetype == MOVETYPE_PUSH || trace.ent == blocker )
			return trace.startsolid;
		return false;
	}

	return trace.startsolid;
}

static int SV_TryThink( edict_t *ent, float frametime, float time )
{
	float thinktime = ent->v.nextthink;
	if( thinktime <= 0.0f || thinktime > ( time + frametime ))
		return false;

	// don't let things stay in the past.
	// it is possible to start that way
	// by a trigger with a local time.
	if( thinktime < time )
		thinktime = time;

	ent->v.nextthink = 0.0f;
	server.globals->time = thinktime;
	server.dll.pfnThink( ent );

	return true;
}

static int SV_RunThink( edict_t *ent )
{
	if( !FBitSet( ent->v.flags, FL_KILLME ))
	{
		if( !SV_TryThink( ent, server.frametime, server.time ))
			return true;
	}

	if( FBitSet( ent->v.flags, FL_KILLME ))
		edict_free( ent );

	return !ent->free;
}

int SV_PlayerRunThink( edict_t *ent, float frametime, float time )
{
	if( !FBitSet( ent->v.flags, FL_KILLME|FL_DORMANT ))
	{
		if( !SV_TryThink( ent, frametime, time ))
			return true;
	}

	if( FBitSet( ent->v.flags, FL_KILLME ))
		ClearBits( ent->v.flags, FL_KILLME );

	return !ent->free;
}

void SV_Impact( edict_t *e1, edict_t *e2, trace_t *trace )
{
	server.globals->time = server.time;

	if( FBitSet( e1->v.flags|e2->v.flags, FL_KILLME ))
		return;

	if( e1->v.solid != SOLID_NOT )
	{
		trace_to_globals( trace );
		server.dll.pfnTouch( e1, e2 );
	}

	if( e2->v.solid != SOLID_NOT )
	{
		trace_to_globals( trace );
		server.dll.pfnTouch( e2, e1 );
	}
}

static void SV_AngularMove( edict_t *ent, float frametime, float friction )
{
	float	adjustment;

	VectorMA( ent->v.angles, frametime, ent->v.avelocity, ent->v.angles );
	if( friction == 0.0f ) return;

	adjustment = frametime * (STOP_SPEED / 10.0f) * FRICTION * fabs( friction );

	for( int i = 0; i < 3; i++ )
	{
		if( ent->v.avelocity[i] > 0.0f )
		{
			ent->v.avelocity[i] -= adjustment;
			if( ent->v.avelocity[i] < 0.0f )
				ent->v.avelocity[i] = 0.0f;
		}
		else
		{
			ent->v.avelocity[i] += adjustment;
			if( ent->v.avelocity[i] > 0.0f )
				ent->v.avelocity[i] = 0.0f;
		}
	}
}

static void SV_LinearMove( edict_t *ent, float frametime, float friction )
{
	float	adjustment;

	VectorMA( ent->v.origin, frametime, ent->v.velocity, ent->v.origin );
	if( friction == 0.0f ) return;

	adjustment = frametime * (STOP_SPEED / 10.0f) * FRICTION * fabs( friction );

	for( int i = 0; i < 3; i++ )
	{
		if( ent->v.velocity[i] > 0.0f )
		{
			ent->v.velocity[i] -= adjustment;
			if( ent->v.velocity[i] < 0.0f )
				ent->v.velocity[i] = 0.0f;
		}
		else
		{
			ent->v.velocity[i] += adjustment;
			if( ent->v.velocity[i] > 0.0f )
				ent->v.velocity[i] = 0.0f;
		}
	}
}

static float SV_RecursiveWaterLevel( vec3_t origin, float out, float in, int count )
{
	float	offset;

	offset = ((out - in) * 0.5f) + in;
	if( ++count > 5 ) return offset;

	vec3_t point = { origin[0], origin[1], origin[2] + offset };

	if( SV_PointContents( point ) == CONTENTS_WATER )
		return SV_RecursiveWaterLevel( origin, out, offset, count );
	return SV_RecursiveWaterLevel( origin, offset, in, count );
}

static float SV_Submerged( edict_t *ent )
{
	float	start, bottom;
	vec3_t	center;

	VectorAverage( ent->v.absmin, ent->v.absmax, center );
	start = ent->v.absmin[2] - center[2];

	switch( ent->v.waterlevel )
	{
	case 1:
		bottom = SV_RecursiveWaterLevel( center, 0.0f, start, 0 );
		return bottom - start;
	case 3:
	{
		vec3_t point = { center[0], center[1], ent->v.absmax[2] };
		if( SV_PointContents( point ) == CONTENTS_WATER )
			return (ent->v.maxs[2] - ent->v.mins[2]);
	}
		// intentionally fallthrough
	case 2:
		bottom = SV_RecursiveWaterLevel( center, ent->v.absmax[2] - center[2], 0.0f, 0 );
		return bottom - start;
	}

	return 0.0f;
}

static int SV_CheckWater( edict_t *ent )
{
	int	cont, truecont;
	vec3_t	point;

	point[0] = (ent->v.absmax[0] + ent->v.absmin[0]) * 0.5f;
	point[1] = (ent->v.absmax[1] + ent->v.absmin[1]) * 0.5f;
	point[2] = (ent->v.absmin[2] + 1.0f);

	ent->v.watertype = CONTENTS_EMPTY;
	ent->v.waterlevel = 0;

	cont = SV_PointContents( point );

	if( cont <= CONTENTS_WATER && cont > CONTENTS_TRANSLUCENT )
	{
		truecont = SV_TruePointContents( point );

		ent->v.watertype = cont;
		ent->v.waterlevel = 1;

		if( ent->v.absmin[2] != ent->v.absmax[2] )
		{
			point[2] = (ent->v.absmin[2] + ent->v.absmax[2]) * 0.5f;

			cont = SV_PointContents( point );

			if( cont <= CONTENTS_WATER && cont > CONTENTS_TRANSLUCENT )
			{
				ent->v.waterlevel = 2;

				VectorAdd( point, ent->v.view_ofs, point );
				cont = SV_PointContents( point );

				if( cont <= CONTENTS_WATER && cont > CONTENTS_TRANSLUCENT )
					ent->v.waterlevel = 3;
			}
		}
		else
		{
			// a point entity
			ent->v.waterlevel = 3;
		}

		// Quake2 feature. Probably never was used in Half-Life...
		if( truecont <= CONTENTS_CURRENT_0 && truecont >= CONTENTS_CURRENT_DOWN )
		{
			float speed = 150.0f * ent->v.waterlevel / 3.0f;
			const float *dir = current_table[CONTENTS_CURRENT_0 - truecont];

			VectorMA( ent->v.basevelocity, speed, dir, ent->v.basevelocity );
		}
	}

	return (ent->v.waterlevel > 1);
}

static int SV_CheckMover( edict_t *ent )
{
	edict_t	*gnd = ent->v.groundentity;

	if( !valid_edict( gnd ))
		return false;

	if( gnd->v.movetype != MOVETYPE_PUSH )
		return false;

	if( VectorIsNull( gnd->v.velocity ) && VectorIsNull( gnd->v.avelocity ))
		return false;

	return true;
}

static int SV_ClipVelocity( vec3_t in, vec3_t normal, vec3_t out, float overbounce )
{
	float	backoff;
	int	blocked;

	blocked = 0;
	if( normal[2] > 0.0f ) blocked |= 1;	// floor
	if( !normal[2] ) blocked |= 2;	// step

	backoff = DotProduct( in, normal ) * overbounce;

	for( int i = 0; i < 3; i++ )
	{
		float change = normal[i] * backoff;
		out[i] = in[i] - change;

		if( out[i] > -1.0f && out[i] < 1.0f )
			out[i] = 0.0f;
	}

	return blocked;
}

static int SV_FlyMove( edict_t *ent, float time, trace_t *steptrace )
{
	int	i, j, numplanes, blocked;
	vec3_t	dir, end, planes[MAX_CLIP_PLANES];
	float	time_left, allFraction;
	int	monsterClip = FBitSet( ent->v.flags, FL_MONSTERCLIP );
	trace_t	trace;

	blocked = 0;
	vec3_t original_velocity = Vec3( ent->v.velocity );
	vec3_t primal_velocity = Vec3( ent->v.velocity );
	vec3_t new_velocity = { 0 };
	numplanes = 0;

	allFraction = 0.0f;
	time_left = time;

	for( int bumpcount = 0; bumpcount < MAX_CLIP_PLANES - 1; bumpcount++ )
	{
		if( VectorIsNull( ent->v.velocity ))
			break;

		VectorMA( ent->v.origin, time_left, ent->v.velocity, end );
		trace = SV_Move( ent->v.origin, ent->v.mins, ent->v.maxs, end, MOVE_NORMAL, ent, monsterClip );

		allFraction += trace.fraction;

		if( trace.allsolid )
		{
			// entity is trapped in another solid
			VectorClear( ent->v.velocity );
			return 4;
		}

		if( trace.fraction > 0.0f )
		{
			// actually covered some distance
			VectorCopy( trace.endpos, ent->v.origin );
			VectorCopy( ent->v.velocity, original_velocity );
			numplanes = 0;
		}

		if( trace.fraction == 1.0f )
			 break; // moved the entire distance

		if( !valid_edict( trace.ent ))
			break; // g-cont. this should never happens

		if( trace.plane.normal[2] > 0.7f )
		{
			blocked |= 1; // floor

			if( trace.ent->v.solid == SOLID_BSP || trace.ent->v.solid == SOLID_SLIDEBOX ||
				trace.ent->v.movetype == MOVETYPE_PUSHSTEP || (trace.ent->v.flags & FL_CLIENT))
			{
				SetBits( ent->v.flags, FL_ONGROUND );
				ent->v.groundentity = trace.ent;
			}
		}

		if( trace.plane.normal[2] == 0.0f )
		{
			blocked |= 2; // step
			if( steptrace ) *steptrace = trace; // save for player extrafriction
		}

		// run the impact function
		SV_Impact( ent, trace.ent, &trace );

		// break if removed by the impact function
		if( ent->free ) break;

		time_left -= time_left * trace.fraction;

		// clipped to another plane
		if( numplanes >= MAX_CLIP_PLANES )
		{
			// this shouldn't really happen
			VectorClear( ent->v.velocity );
			break;
		}

		VectorCopy( trace.plane.normal, planes[numplanes] );
		numplanes++;

		// modify original_velocity so it parallels all of the clip planes
		for( i = 0; i < numplanes; i++ )
		{
			SV_ClipVelocity( original_velocity, planes[i], new_velocity, 1.0f );

			for( j = 0; j < numplanes; j++ )
			{
				if( j != i )
				{
					if( DotProduct( new_velocity, planes[j] ) < 0.0f )
						break; // not ok
				}
			}

			if( j == numplanes )
				break;
		}

		if( i != numplanes )
		{
			// go along this plane
			VectorCopy( new_velocity, ent->v.velocity );
		}
		else
		{
			// go along the crease
			if( numplanes != 2 )
			{
				VectorClear( ent->v.velocity );
				break;
			}

			CrossProduct( planes[0], planes[1], dir );
			float d = DotProduct( dir, ent->v.velocity );
			VectorScale( dir, d, ent->v.velocity );
		}

		// if current velocity is against the original velocity,
		// stop dead to avoid tiny occilations in sloping corners
		if( DotProduct( ent->v.velocity, primal_velocity ) <= 0.0f )
		{
			VectorClear( ent->v.velocity );
			break;
		}
	}

	if( allFraction == 0.0f )
		VectorClear( ent->v.velocity );

	return blocked;
}

static void SV_AddGravity( edict_t *ent )
{
	float	ent_gravity;

	if( ent->v.gravity )
		ent_gravity = ent->v.gravity;
	else ent_gravity = 1.0f;

	// add gravity incorrectly
	ent->v.velocity[2] -= ( ent_gravity * GRAVITY * server.frametime );
	ent->v.velocity[2] += ( ent->v.basevelocity[2] * server.frametime );
	ent->v.basevelocity[2] = 0.0f;

	// bound velocity
	SV_CheckVelocity( ent );
}

static int SV_AllowPushRotate( edict_t *ent )
{
	const Model *mod = model_get( ent->v.modelindex );

	return !mod || mod->type != MODEL_BRUSH;
}

static trace_t SV_PushEntity( edict_t *ent, const vec3_t lpush, const vec3_t apush, int *blocked, float flDamage )
{
	trace_t	trace;
	int	monsterBlock;
	int	monsterClip;
	int	type;
	vec3_t	end;

	monsterClip = FBitSet( ent->v.flags, FL_MONSTERCLIP );
	VectorAdd( ent->v.origin, lpush, end );

	if( ent->v.movetype == MOVETYPE_FLYMISSILE )
		type = TRACE_MISSILE;
	else if( ent->v.solid == SOLID_TRIGGER || ent->v.solid == SOLID_NOT )
		type = TRACE_NO_MONSTERS; // only clip against bmodels
	else type = MOVE_NORMAL;

	trace = SV_Move( ent->v.origin, ent->v.mins, ent->v.maxs, end, type, ent, monsterClip );

	if( trace.fraction != 0.0f )
	{
		VectorCopy( trace.endpos, ent->v.origin );

		if( server.active && apush[YAW] && ( ent->v.flags & FL_CLIENT ))
		{
			ent->v.avelocity[1] += apush[1];
			ent->v.fixangle = 2;
		}

		// don't rotate pushables!
		if( SV_AllowPushRotate( ent ))
			ent->v.angles[YAW] += trace.fraction * apush[YAW];
	}

	SV_LinkEdict( ent, true );

	if( ent->v.movetype == MOVETYPE_WALK || ent->v.movetype == MOVETYPE_STEP || ent->v.movetype == MOVETYPE_PUSHSTEP )
		monsterBlock = true;
	else monsterBlock = false;

	if( blocked )
	{
		// more accuracy blocking code
		if( monsterBlock )
			*blocked = ( fabsf( ent->v.origin[0] - end[0] ) > 0.1f || fabsf( ent->v.origin[1] - end[1] ) > 0.1f || fabsf( ent->v.origin[2] - end[2] ) > 0.1f ); // can't move full distance
		else *blocked = true;
	}

	// so we can run impact function afterwards.
	if( valid_edict( trace.ent ))
		SV_Impact( ent, trace.ent, &trace );

	return trace;
}

static int SV_CanPushed( edict_t *ent )
{
	// filter movetypes to collide with
	switch( ent->v.movetype )
	{
	case MOVETYPE_NONE:
	case MOVETYPE_PUSH:
	case MOVETYPE_FOLLOW:
	case MOVETYPE_NOCLIP:
		return false;
	}
	return true;
}

static int SV_CanBlock( edict_t *ent )
{
	if( ent->v.mins[0] == ent->v.maxs[0] )
		return false;

	if( ent->v.solid == SOLID_NOT || ent->v.solid == SOLID_TRIGGER )
	{
		// clear bounds for deadbody
		ent->v.mins[0] = ent->v.mins[1] = 0;
		VectorCopy( ent->v.mins, ent->v.maxs );
		return false;
	}

	return true;
}

// What a pusher may move, in order: all that is near where it was and where it is now, so also what stands on it.
static uint16_t movable[MAX_ENTITIES];

static int list_movable( const edict_t *pusher, const vec3_t old_mins, const vec3_t old_maxs )
{
	vec3_t	low, high;

	for( int i = 0; i < 3; i++ )
	{
		low[i] = fminf( old_mins[i], pusher->v.absmin[i] ) - 2.0f;
		high[i] = fmaxf( old_maxs[i], pusher->v.absmax[i] ) + 2.0f;
	}
	return link_list( movable, low, high, 0 );
}

static edict_t *SV_PushMove( edict_t *pusher, float movetime )
{
	int		oldsolid;
	vec3_t		mins, maxs, lmove, old_mins, old_maxs;
	Pushed	*pushed_p;

	if( VectorIsNull( pusher->v.velocity ))
	{
		pusher->v.ltime += movetime;
		return NULL;
	}

	for( int i = 0; i < 3; i++ )
	{
		lmove[i] = pusher->v.velocity[i] * movetime;
		mins[i] = pusher->v.absmin[i] + lmove[i];
		maxs[i] = pusher->v.absmax[i] + lmove[i];
	}

	pushed_p = pushed;

	// save the pusher's original position
	pushed_p->ent = pusher;
	VectorCopy( pusher->v.origin, pushed_p->origin );
	VectorCopy( pusher->v.angles, pushed_p->angles );
	pushed_p++;

	VectorCopy( pusher->v.absmin, old_mins );
	VectorCopy( pusher->v.absmax, old_maxs );

	// move the pusher to it's final position
	SV_LinearMove( pusher, movetime, 0.0f );
	SV_LinkEdict( pusher, false );
	pusher->v.ltime += movetime;
	oldsolid = pusher->v.solid;

	// non-solid pushers can't push anything
	if( pusher->v.solid == SOLID_NOT )
		return NULL;

	// see if any solid entities are inside the final position
	int near_by = list_movable( pusher, old_mins, old_maxs );
	for( int m = 0; m < near_by; m++ )
	{
		edict_t *check = edict_num( movable[m] );
		int block, standing;
		if( !valid_edict( check )) continue;

		// filter movetypes to collide with
		if( !SV_CanPushed( check ))
			continue;

		// if the entity is standing on the pusher, it will definately be moved
		standing = ( FBitSet( check->v.flags, FL_ONGROUND ) && check->v.groundentity == pusher );
		if( !standing )
		{
			if( check->v.absmin[0] >= maxs[0]
			 || check->v.absmin[1] >= maxs[1]
			 || check->v.absmin[2] >= maxs[2]
			 || check->v.absmax[0] <= mins[0]
			 || check->v.absmax[1] <= mins[1]
			 || check->v.absmax[2] <= mins[2] )
				continue;
		}

		pusher->v.solid = SOLID_NOT;
		block = SV_TestEntityPosition( check, pusher );
		pusher->v.solid = oldsolid;
		if( block ) continue;

		// see if the ent's bbox is inside the pusher's final position
		if( !standing && !SV_TestEntityPosition( check, NULL ))
			continue;

		// remove the onground flag for non-players
		if( check->v.movetype != MOVETYPE_WALK )
			check->v.flags &= ~FL_ONGROUND;

		if( pushed_p == pushed + MAX_PUSHED )
			continue;

		// save original position of contacted entity
		pushed_p->ent = check;
		VectorCopy( check->v.origin, pushed_p->origin );
		VectorCopy( check->v.angles, pushed_p->angles );
		pushed_p++;

		// try moving the contacted entity
		pusher->v.solid = SOLID_NOT;
		SV_PushEntity( check, lmove, vec3_origin, &block, pusher->v.dmg );
		pusher->v.solid = oldsolid;

		// if it is still inside the pusher, block
		if( SV_TestEntityPosition( check, NULL ) && block )
		{
			if( !SV_CanBlock( check ))
				continue;

			pusher->v.ltime -= movetime;

			// move back any entities we already moved
			// go backwards, so if the same entity was pushed
			// twice, it goes back to the original position
			for( Pushed *p = pushed_p - 1; p >= pushed; p-- )
			{
				VectorCopy( p->origin, p->ent->v.origin );
				VectorCopy( p->angles, p->ent->v.angles );
				SV_LinkEdict( p->ent, (p->ent == check) );
			}
			return check;
		}
	}

	return NULL;
}

static edict_t *SV_PushRotate( edict_t *pusher, float movetime )
{
	int		oldsolid;
	float		start_l[3][4], end_l[3][4];
	vec3_t		lmove, amove, old_mins, old_maxs;
	Pushed	*pushed_p;
	vec3_t		org, org2, temp;

	if( VectorIsNull( pusher->v.avelocity ))
	{
		pusher->v.ltime += movetime;
		return NULL;
	}

	for( int i = 0; i < 3; i++ )
		amove[i] = pusher->v.avelocity[i] * movetime;

	// create pusher initial position
	turn_matrix( pusher->v.angles, pusher->v.origin, start_l );

	pushed_p = pushed;

	// save the pusher's original position
	pushed_p->ent = pusher;
	VectorCopy( pusher->v.origin, pushed_p->origin );
	VectorCopy( pusher->v.angles, pushed_p->angles );
	pushed_p++;

	VectorCopy( pusher->v.absmin, old_mins );
	VectorCopy( pusher->v.absmax, old_maxs );

	// move the pusher to it's final position
	SV_AngularMove( pusher, movetime, pusher->v.friction );
	SV_LinkEdict( pusher, false );
	pusher->v.ltime += movetime;
	oldsolid = pusher->v.solid;

	// non-solid pushers can't push anything
	if( pusher->v.solid == SOLID_NOT )
		return NULL;

	// create pusher final position
	turn_matrix( pusher->v.angles, pusher->v.origin, end_l );

	// see if any solid entities are inside the final position
	int near_by = list_movable( pusher, old_mins, old_maxs );
	for( int m = 0; m < near_by; m++ )
	{
		edict_t *check = edict_num( movable[m] );
		int block, standing;
		if( !valid_edict( check ))
			continue;

		// filter movetypes to collide with
		if( !SV_CanPushed( check ))
			continue;

		// if the entity is standing on the pusher, it will definately be moved
		standing = (( check->v.flags & FL_ONGROUND ) && check->v.groundentity == pusher );
		if( !standing )
		{
			if( check->v.absmin[0] >= pusher->v.absmax[0]
			|| check->v.absmin[1] >= pusher->v.absmax[1]
			|| check->v.absmin[2] >= pusher->v.absmax[2]
			|| check->v.absmax[0] <= pusher->v.absmin[0]
			|| check->v.absmax[1] <= pusher->v.absmin[1]
			|| check->v.absmax[2] <= pusher->v.absmin[2] )
				continue;
		}

		pusher->v.solid = SOLID_NOT;
		block = SV_TestEntityPosition( check, pusher );
		pusher->v.solid = oldsolid;
		if( block ) continue;

		// see if the ent's bbox is inside the pusher's final position
		if( !standing && !SV_TestEntityPosition( check, NULL ))
			continue;

		if( pushed_p == pushed + MAX_PUSHED )
			continue;

		// save original position of contacted entity
		pushed_p->ent = check;
		VectorCopy( check->v.origin, pushed_p->origin );
		VectorCopy( check->v.angles, pushed_p->angles );
		pushed_p->fixangle = check->v.fixangle;
		pushed_p++;

		// calculate destination position
		if( check->v.movetype == MOVETYPE_PUSHSTEP || check->v.movetype == MOVETYPE_STEP )
			VectorAverage( check->v.absmin, check->v.absmax, org );
		else VectorCopy( check->v.origin, org );

		turn_into( start_l, org, temp );
		turn_out_of( end_l, temp, org2 );
		VectorSubtract( org2, org, lmove );

		// i can't clear FL_ONGROUND in all cases because many bad things may be happen
		if( check->v.movetype != MOVETYPE_WALK )
		{
			if( lmove[2] != 0.0f ) check->v.flags &= ~FL_ONGROUND;
			if( lmove[2] < 0.0f && !pusher->v.dmg )
				lmove[2] = 0.0f; // let's the free falling
		}

		// try moving the contacted entity
		pusher->v.solid = SOLID_NOT;
		SV_PushEntity( check, lmove, amove, &block, pusher->v.dmg );
		pusher->v.solid = oldsolid;

		// pushed entity blocked by wall
		if( block && check->v.movetype != MOVETYPE_WALK )
			check->v.flags &= ~FL_ONGROUND;

		// if it is still inside the pusher, block
		if( SV_TestEntityPosition( check, NULL ) && block )
		{
			if( !SV_CanBlock( check ))
				continue;

			pusher->v.ltime -= movetime;

			// move back any entities we already moved
			// go backwards, so if the same entity was pushed
			// twice, it goes back to the original position
			for( Pushed *p = pushed_p - 1; p >= pushed; p-- )
			{
				VectorCopy( p->origin, p->ent->v.origin );
				VectorCopy( p->angles, p->ent->v.angles );
				SV_LinkEdict( p->ent, (p->ent == check) );
				p->ent->v.fixangle = p->fixangle;
			}
			return check;
		}
	}

	return NULL;
}

static void SV_Physics_Pusher( edict_t *ent )
{
	float	oldtime;
	float	thinktime, movetime;
	edict_t	*pBlocker;

	pBlocker = NULL;
	oldtime = ent->v.ltime;
	thinktime = ent->v.nextthink;

	if( thinktime < oldtime + server.frametime )
	{
		movetime = thinktime - oldtime;
		if( movetime < 0.0f ) movetime = 0.0f;
	}
	else movetime = server.frametime;

	if( movetime )
	{
		if( !VectorIsNull( ent->v.avelocity ))
		{
			if( !VectorIsNull( ent->v.velocity ))
			{
				pBlocker = SV_PushRotate( ent, movetime );

				if( !pBlocker )
				{
					float oldtime2 = ent->v.ltime;

					// reset the local time to what it was before we rotated
					ent->v.ltime = oldtime;
					pBlocker = SV_PushMove( ent, movetime );
					if( ent->v.ltime < oldtime2 )
						ent->v.ltime = oldtime2;
				}
			}
			else
			{
				pBlocker = SV_PushRotate( ent, movetime );
			}
		}
		else
		{
			pBlocker = SV_PushMove( ent, movetime );
		}
	}

	// if the pusher has a "blocked" function, call it
	// otherwise, just stay in place until the obstacle is gone
	if( pBlocker ) server.dll.pfnBlocked( ent, pBlocker );

	for( int i = 0; i < 3; i++ )
	{
		if( ent->v.angles[i] < -3600.0f || ent->v.angles[i] > 3600.0f )
			ent->v.angles[i] = fmodf( ent->v.angles[i], 3600.0f );
	}

	if( thinktime > oldtime && (( ent->v.flags & FL_ALWAYSTHINK ) || thinktime <= ent->v.ltime ))
	{
		ent->v.nextthink = 0.0f;
		server.globals->time = server.time;
		server.dll.pfnThink( ent );
	}
}

static void SV_Physics_Follow( edict_t *ent )
{
	edict_t	*parent;

	// regular thinking
	if( !SV_RunThink( ent )) return;

	parent = ent->v.aiment;

	if( !valid_edict( parent ))
	{
		ent->v.movetype = MOVETYPE_NONE;
		return;
	}

	VectorAdd( parent->v.origin, ent->v.v_angle, ent->v.origin );
	VectorCopy( parent->v.angles, ent->v.angles );

	SV_LinkEdict( ent, true );
}

static void SV_Physics_Noclip( edict_t *ent )
{
	// regular thinking
	if( !SV_RunThink( ent )) return;

	SV_CheckWater( ent );

	VectorMA( ent->v.origin, server.frametime, ent->v.velocity,  ent->v.origin );
	VectorMA( ent->v.angles, server.frametime, ent->v.avelocity, ent->v.angles );

	// noclip ents never touch triggers
	SV_LinkEdict( ent, false );
}

static void SV_CheckWaterTransition( edict_t *ent )
{
	vec3_t	point;
	int	cont;

	point[0] = (ent->v.absmax[0] + ent->v.absmin[0]) * 0.5f;
	point[1] = (ent->v.absmax[1] + ent->v.absmin[1]) * 0.5f;
	point[2] = (ent->v.absmin[2] + 1.0f);

	cont = SV_PointContents( point );

	if( !ent->v.watertype )
	{
		// just spawned here
		ent->v.watertype = cont;
		ent->v.waterlevel = 1;
		return;
	}

	if( cont <= CONTENTS_WATER && cont > CONTENTS_TRANSLUCENT )
	{
		if( ent->v.watertype == CONTENTS_EMPTY )
		{
			// just crossed into water
			sound_start( ent, CHAN_AUTO, "player/pl_wade1.wav", 1.0f, ATTN_NORM, 0, 100 );
			ent->v.velocity[2] *= 0.5f;
		}

		ent->v.watertype = cont;
		ent->v.waterlevel = 1;

		if( ent->v.absmin[2] != ent->v.absmax[2] )
		{
			point[2] = (ent->v.absmin[2] + ent->v.absmax[2]) * 0.5f;
			cont = SV_PointContents( point );

			if( cont <= CONTENTS_WATER && cont > CONTENTS_TRANSLUCENT )
			{
				ent->v.waterlevel = 2;
				VectorAdd( point, ent->v.view_ofs, point );
				cont = SV_PointContents( point );
				if( cont <= CONTENTS_WATER && cont > CONTENTS_TRANSLUCENT )
					ent->v.waterlevel = 3;
			}
		}
		else
		{
			// point entity
			ent->v.waterlevel = 3;
		}
	}
	else
	{
		if( ent->v.watertype != CONTENTS_EMPTY )
		{
			// just crossed into water
			sound_start( ent, CHAN_AUTO, "player/pl_wade3.wav", 1.0f, ATTN_NORM, 0, 100 );
		}
		ent->v.watertype = CONTENTS_EMPTY;
		ent->v.waterlevel = 0;
	}
}

static void SV_Physics_Toss( edict_t *ent )
{
	trace_t	trace;
	vec3_t	move;
	float	backoff;
	edict_t	*ground;

	SV_CheckWater( ent );

	// regular thinking
	if( !SV_RunThink( ent )) return;

	ground = ent->v.groundentity;

	if( ent->v.velocity[2] > 0 )
		ClearBits( ent->v.flags, FL_ONGROUND );

	if( !valid_edict( ground ) || FBitSet( ground->v.flags, FL_MONSTER|FL_CLIENT ))
		ClearBits( ent->v.flags, FL_ONGROUND );

	// if on ground and not moving, return.
	if( FBitSet( ent->v.flags, FL_ONGROUND ) && VectorIsNull( ent->v.velocity ))
	{
		VectorClear( ent->v.avelocity );

		if( VectorIsNull( ent->v.basevelocity ))
			return;	// at rest
	}

	SV_CheckVelocity( ent );

	// add gravity
	switch( ent->v.movetype )
	{
	case MOVETYPE_FLY:
	case MOVETYPE_FLYMISSILE:
	case MOVETYPE_BOUNCEMISSILE:
		break;
	default:
		SV_AddGravity( ent );
		break;
	}

	// move angles (with friction)
	switch( ent->v.movetype )
	{
	case MOVETYPE_TOSS:
	case MOVETYPE_BOUNCE:
		SV_AngularMove( ent, server.frametime, ent->v.friction );
		break;
	default:
		SV_AngularMove( ent, server.frametime, 0.0f );
		break;
	}

	// move origin
	// Base velocity is not properly accounted for since this entity will move again
	// after the bounce without taking it into account
	VectorAdd( ent->v.velocity, ent->v.basevelocity, ent->v.velocity );

	SV_CheckVelocity( ent );
	VectorScale( ent->v.velocity, server.frametime, move );

	VectorSubtract( ent->v.velocity, ent->v.basevelocity, ent->v.velocity );

	trace = SV_PushEntity( ent, move, vec3_origin, NULL, 0.0f );
	if( ent->free ) return;

	SV_CheckVelocity( ent );

	if( trace.allsolid )
	{
		// entity is trapped in another solid
		VectorClear( ent->v.avelocity );
		VectorClear( ent->v.velocity );
		return;
	}

	if( trace.fraction == 1.0f )
	{
		SV_CheckWaterTransition( ent );
		return;
	}

	if( ent->v.movetype == MOVETYPE_BOUNCE )
		backoff = 2.0f - ent->v.friction;
	else if( ent->v.movetype == MOVETYPE_BOUNCEMISSILE )
		backoff = 2.0f;
	else backoff = 1.0f;

	SV_ClipVelocity( ent->v.velocity, trace.plane.normal, ent->v.velocity, backoff );

	// stop if on ground
	if( trace.plane.normal[2] > 0.7f )
	{
		float	vel;

		VectorAdd( ent->v.velocity, ent->v.basevelocity, move );
		vel = DotProduct( move, move );

		if( ent->v.velocity[2] < GRAVITY * server.frametime )
		{
			// we're rolling on the ground, add static friction.
			ent->v.groundentity = trace.ent;
			ent->v.flags |= FL_ONGROUND;
			ent->v.velocity[2] = 0.0f;
		}

		if( vel < 900.0f || ( ent->v.movetype != MOVETYPE_BOUNCE && ent->v.movetype != MOVETYPE_BOUNCEMISSILE ))
		{
			ent->v.flags |= FL_ONGROUND;
			ent->v.groundentity = trace.ent;
			VectorClear( ent->v.avelocity );
			VectorClear( ent->v.velocity );
		}
		else
		{
			VectorScale( ent->v.velocity, (1.0f - trace.fraction) * server.frametime * 0.9f, move );
			VectorMA( move, (1.0f - trace.fraction) * server.frametime * 0.9f, ent->v.basevelocity, move );
			trace = SV_PushEntity( ent, move, vec3_origin, NULL, 0.0f );
			if( ent->free ) return;
		}
	}

	// check for in water
	SV_CheckWaterTransition( ent );
}

static void SV_Physics_Step( edict_t *ent )
{
	int	inwater;
	int	wasonground;
	int	wasonmover;
	vec3_t	mins, maxs;
	vec3_t	point;
	trace_t	trace;

	SV_WaterMove( ent );
	SV_CheckVelocity( ent );

	wasonground = (ent->v.flags & FL_ONGROUND);
	wasonmover = SV_CheckMover( ent );
	inwater = SV_CheckWater( ent );

	if( FBitSet( ent->v.flags, FL_FLOAT ) && ent->v.waterlevel > 0 )
	{
		float buoyancy = SV_Submerged( ent ) * ent->v.skin * server.frametime;

		SV_AddGravity( ent );
		ent->v.velocity[2] += buoyancy;
	}

	if( !wasonground )
	{
		if( !FBitSet( ent->v.flags, FL_FLY ))
		{
			if( !FBitSet( ent->v.flags, FL_SWIM ) || ( ent->v.waterlevel <= 0 ))
			{
				if( !inwater )
					SV_AddGravity( ent );
			}
		}
	}

	if( !VectorIsNull( ent->v.velocity ) || !VectorIsNull( ent->v.basevelocity ))
	{
		ent->v.flags &= ~FL_ONGROUND;

		if(( wasonground || wasonmover ) && ( ent->v.health > 0 || SV_CheckBottom( ent, MOVE_NORMAL )))
		{
			float	*vel = ent->v.velocity;
			float	control, speed, newspeed;
			float	friction;

			speed = sqrtf(( vel[0] * vel[0] ) + ( vel[1] * vel[1] ));	// DotProduct2D

			if( speed )
			{
				friction = FRICTION * ent->v.friction;	// factor
				ent->v.friction = 1.0f; // g-cont. ???
				if( wasonmover ) friction *= 0.5f; // add a little friction

				control = (speed < STOP_SPEED) ? STOP_SPEED : speed;
				newspeed = speed - (server.frametime * control * friction);
				if( newspeed < 0 ) newspeed = 0;
				newspeed /= speed;

				vel[0] = vel[0] * newspeed;
				vel[1] = vel[1] * newspeed;
			}
		}

		VectorAdd( ent->v.velocity, ent->v.basevelocity, ent->v.velocity );
		SV_CheckVelocity( ent );

		SV_FlyMove( ent, server.frametime, NULL );
		if( ent->free ) return;

		SV_CheckVelocity( ent );
		VectorSubtract( ent->v.velocity, ent->v.basevelocity, ent->v.velocity );
		SV_CheckVelocity( ent );

		VectorAdd( ent->v.origin, ent->v.mins, mins );
		VectorAdd( ent->v.origin, ent->v.maxs, maxs );

		point[2] = mins[2] - 1.0f;

		for( int x = 0; x <= 1; x++ )
		{
			if( FBitSet( ent->v.flags, FL_ONGROUND ))
				break;

			for( int y = 0; y <= 1; y++ )
			{
				point[0] = x ? maxs[0] : mins[0];
				point[1] = y ? maxs[1] : mins[1];

				trace = SV_Move( point, vec3_origin, vec3_origin, point, MOVE_NORMAL, ent, false );

				if( trace.startsolid )
				{
					SetBits( ent->v.flags, FL_ONGROUND );
					ent->v.groundentity = trace.ent;
					ent->v.friction = 1.0f;
					break;
				}
			}
		}

		SV_LinkEdict( ent, true );
	}
	else
	{
		if( server.globals->force_retouch != 0 )
		{
			int monsterClip = FBitSet( ent->v.flags, FL_MONSTERCLIP );
			trace = SV_Move( ent->v.origin, ent->v.mins, ent->v.maxs, ent->v.origin, MOVE_NORMAL, ent, monsterClip );

			// hentacle impact code
			if(( trace.fraction < 1.0f || trace.startsolid ) && valid_edict( trace.ent ))
			{
				SV_Impact( ent, trace.ent, &trace );
				if( ent->free ) return;
			}
		}
	}

	if( !SV_RunThink( ent )) return;
	SV_CheckWaterTransition( ent );

}

static void SV_Physics_None( edict_t *ent )
{
	SV_RunThink( ent );
}

static void SV_Physics_Entity( edict_t *ent )
{
	SV_UpdateBaseVelocity( ent );

	if( !FBitSet( ent->v.flags, FL_BASEVELOCITY ) && !VectorIsNull( ent->v.basevelocity ))
	{
		// Apply momentum (add in half of the previous frame of velocity first)
		VectorMA( ent->v.velocity, 1.0f + (server.frametime * 0.5f), ent->v.basevelocity, ent->v.velocity );
		VectorClear( ent->v.basevelocity );
	}

	if( FBitSet( ent->v.flags, FL_BASEVELOCITY )) ent->v.flags &= ~FL_BASEVELOCITY;     // a write costs as much as a read

	if( server.globals->force_retouch != 0.0f )
	{
		// force retouch even for stationary
		SV_LinkEdict( ent, true );
	}

	switch( ent->v.movetype )
	{
	case MOVETYPE_NONE:
		SV_Physics_None( ent );
		break;
	case MOVETYPE_NOCLIP:
		SV_Physics_Noclip( ent );
		break;
	case MOVETYPE_FOLLOW:
		SV_Physics_Follow( ent );
		break;
	case MOVETYPE_STEP:
	case MOVETYPE_PUSHSTEP:
		SV_Physics_Step( ent );
		break;
	case MOVETYPE_FLY:
	case MOVETYPE_TOSS:
	case MOVETYPE_BOUNCE:
	case MOVETYPE_FLYMISSILE:
	case MOVETYPE_BOUNCEMISSILE:
		SV_Physics_Toss( ent );
		break;
	case MOVETYPE_PUSH:
		SV_Physics_Pusher( ent );
		break;
	}

	// g-cont. don't alow free entities during loading because
	// this produce a corrupted baselines
	if( server.active && FBitSet( ent->v.flags, FL_KILLME ))
		edict_free( ent );
}

// One step of the game: every entity but the player. Time moves on afterwards.
// Most entities only wait for something. The rest of this file would find the same out in many more reads from slow memory.
static inline int at_rest( const edict_t *ent )
{
	float	next = ent->v.nextthink;
	int	type = ent->v.movetype;

	if( type == MOVETYPE_PUSH ? next > ent->v.ltime : type != MOVETYPE_NONE || ( next > 0.0f && next <= server.time + server.frametime ))
		return false;
	return !FBitSet( ent->v.flags, FL_KILLME|FL_BASEVELOCITY|FL_ONGROUND );
}

void physics_frame( float seconds )
{
	server.frametime = seconds;
	server.globals->frametime = seconds;
	server.globals->time = server.time;
	server.globals->maxEntities = server.count;
	server.dll.pfnStartFrame();

	for( int i = 0; i < server.count; i++ )
	{
		edict_t *ent = edict_num( i );

		if( i != PLAYER && !( server.globals->force_retouch == 0.0f && at_rest( ent )) && !ent->free )
			SV_Physics_Entity( ent );
	}

	if( server.globals->force_retouch != 0.0f )
		server.globals->force_retouch--;
}
