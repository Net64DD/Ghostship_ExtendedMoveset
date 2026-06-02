/**
 * Extended Moveset v1.03b - Ghostship/HM64 Mod Port
 *
 * Ports the Extended Moveset sm64ex patch as a mod using the Ghostship event API.
 *
 * New moves:
 *   Spin Jump           - Circular stick input while jumping (from ground or air)
 *   Spin Pound          - Z during Spin Jump (spinning ground pound)
 *   Ground Pound Jump   - A on Ground/Spin Pound landing (bouncing jump)
 *   Roll                - Z hold from Long Jump land / GP land / Crouch
 *   Roll Air            - R_TRIG during Roll or Crouch Slide
 *   Wall Slide          - Run into wall at moderate speed instead of soft-bonking
 *   Ledge Parkour       - B with speed >= 31 while hanging on a ledge
 *   Water Ground Pound  - Z while swimming; A mid-pound to burst forward
 *
 * Additional tweaks:
 *   - Ground Pound mid-air: B for a dive escape
 *   - Dive Slide: Z to roll, B to dive-hop
 *   - Long Jump land + Z + speed > 15 -> Roll
 *   - R_TRIG in Crouching / Crouch Slide -> Roll Air
 *   - Ground Pound into water transitions to Water Ground Pound
 *
 * Note: Surface-transition splash sound (SOUND_ACTION_UNKNOWN431) is omitted
 * because it requires the file-local sWasAtSurface variable. All other
 * behavior matches the patch exactly.
 */

#include "mod.h"
#include "sm64.h"
#include <math.h>
#include "types.h"
#include "port/events/Events.h"
#include "game/mario.h"
#include "game/mario_step.h"
#include "game/level_update.h"
#include "game/mario_actions_stationary.h"
#include "engine/math_util.h"
#include "game/camera.h"
#include "game/rumble_init.h"
#include "game/game_init.h"
#include "sounds.h"
#include "include/mario_animation_ids.h"

static f32 sSpareFloat = 0.0f;
static s32 sSpareInt = 0;
static s16 sSpinDir = 0;
static u16 sSpinBufTimer = 0;
static s32 sAngleQueue[ANGLE_QUEUE_SIZE];
static s16 sLastAngle = 0;
static f32 sLastMag = 0.0f;
static f32 sLedgeEntryVel = 0.0f;
static s32 sInRedirect = 0;
static u32 sSpinLastFrame = 0;

static ListenerID gExecActionListenerID;
static ListenerID gSetActionListenerID;

static int ems_is_custom_action(u32 action) {
    switch (action) {
        case EMS_ACT_SPIN_JUMP:
        case EMS_ACT_SPIN_POUND:
        case EMS_ACT_SPIN_POUND_LAND:
        case EMS_ACT_GROUND_POUND_JUMP:
        case EMS_ACT_ROLL:
        case EMS_ACT_ROLL_AIR:
        case EMS_ACT_WALL_SLIDE:
        case EMS_ACT_LEDGE_PARKOUR:
        case EMS_ACT_WATER_GP:
        case EMS_ACT_WATER_GP_LAND:
        case EMS_ACT_WATER_GP_STROKE:
        case EMS_ACT_WATER_GP_JUMP:
            return 1;
        default:
            return 0;
    }
}

static void ems_update_spin(struct MarioState* m) {
    s16 rawAngle;

    if (sSpinLastFrame == gGlobalTimer) {
        if (sSpinBufTimer > 0)
            m->input |= INPUT_ANALOG_SPIN;
        return;
    }
    sSpinLastFrame = gGlobalTimer;

    rawAngle = atan2s(-m->controller->stickY, m->controller->stickX);

    if (sLastMag > 0.5f && m->intendedMag > 0.5f) {
        s32 angleOverFrames = 0, thisDelta = 0;
        s32 i;
        s16 newDir = sSpinDir;
        s32 wrapped = 0;

        if (rawAngle < sLastAngle) {
            wrapped = (sLastAngle - rawAngle) > 0x8000;
            newDir = (s16)(wrapped ? 1 : -1);
        } else if (rawAngle > sLastAngle) {
            wrapped = (rawAngle - sLastAngle) > 0x8000;
            newDir = (s16)(wrapped ? -1 : 1);
        }

        if (sSpinDir != newDir) {
            for (i = 0; i < ANGLE_QUEUE_SIZE; i++)
                sAngleQueue[i] = 0;
            sSpinDir = newDir;
        } else {
            for (i = ANGLE_QUEUE_SIZE - 1; i > 0; i--) {
                sAngleQueue[i] = sAngleQueue[i - 1];
                angleOverFrames += sAngleQueue[i];
            }
        }

        if (sSpinDir < 0) {
            thisDelta = wrapped ? (s32)((f32)sLastAngle + 0x10000 - rawAngle) : (s32)(sLastAngle - rawAngle);
        } else if (sSpinDir > 0) {
            thisDelta = wrapped ? (s32)((f32)rawAngle + 0x10000 - sLastAngle) : (s32)(rawAngle - sLastAngle);
        }

        sAngleQueue[0] = thisDelta;
        angleOverFrames += thisDelta;

        if (angleOverFrames >= 0xA000)
            sSpinBufTimer = SPIN_TIMER_INPUT;
        if (sSpinBufTimer > 0) {
            m->input |= INPUT_ANALOG_SPIN;
            sSpinBufTimer--;
        }
    } else {
        s32 j;
        sSpinDir = 0;
        sSpinBufTimer = 0;
        for (j = 0; j < ANGLE_QUEUE_SIZE; j++)
            sAngleQueue[j] = 0;
    }

    sLastAngle = rawAngle;
    sLastMag = m->intendedMag;
}

static s32 ems_act_spin_jump(struct MarioState* m) {
    f32 spinFactor;

    if (m->actionTimer == 0) {
        if (m->actionArg == 0) {
            m->vel[1] = 65.0f;
            m->faceAngle[1] = m->intendedYaw;
        }
        m->actionState = (sSpinDir < 0) ? 1 : 0;
        sSpareFloat = 0.0f;
    }
    if (m->actionTimer == 1 || m->actionTimer == 4)
        play_sound(SOUND_ACTION_TWIRL, m->marioObj->header.gfx.cameraToObject);

    spinFactor = (m->actionState == 1) ? -1.0f : 1.0f;

    if (m->input & INPUT_B_PRESSED)
        return set_mario_action(m, ACT_DIVE, 0);

    if (m->input & INPUT_Z_PRESSED) {
        play_sound(SOUND_ACTION_TWIRL, m->marioObj->header.gfx.cameraToObject);
        m->vel[1] = -50.0f;
        mario_set_forward_vel(m, 0.0f);
        m->faceAngle[1] = (m->input & INPUT_NONZERO_ANALOG) ? m->intendedYaw : (s16)sSpareFloat;
        return set_mario_action(m, EMS_ACT_SPIN_POUND, m->actionState);
    }

    play_mario_sound(m, SOUND_ACTION_TERRAIN_JUMP, SOUND_MARIO_YAHOO);
    common_air_action_step(m, ACT_DOUBLE_JUMP_LAND, MARIO_ANIM_TWIRL, AIR_STEP_CHECK_HANG);

    sSpareFloat += 0x2867;
    if (sSpareFloat > 0x10000)
        sSpareFloat -= 0x10000;
    if (sSpareFloat < -0x10000)
        sSpareFloat += 0x10000;
    m->marioObj->header.gfx.angle[1] += (s16)(sSpareFloat * spinFactor);

    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_spin_pound(struct MarioState* m) {
    u32 stepResult;
    f32 spinFactor;

    if (m->actionTimer == 0) {
        m->actionState = (u16)m->actionArg;
        sSpareFloat = 0.0f;
    }
    spinFactor = (m->actionState == 1) ? -1.0f : 1.0f;

    set_mario_animation(m, MARIO_ANIM_TWIRL);

    if (m->input & INPUT_B_PRESSED) {
        mario_set_forward_vel(m, 10.0f);
        m->vel[1] = 35.0f;
        set_mario_action(m, ACT_DIVE, 0);
        return FALSE;
    }

    stepResult = perform_air_step(m, 0);
    if (stepResult == AIR_STEP_LANDED) {
        if (should_get_stuck_in_ground(m)) {
            play_sound(SOUND_MARIO_OOOF2, m->marioObj->header.gfx.cameraToObject);
            m->particleFlags |= PARTICLE_MIST_CIRCLE;
            set_mario_action(m, ACT_BUTT_STUCK_IN_GROUND, 0);
        } else {
            play_mario_heavy_landing_sound(m, SOUND_ACTION_TERRAIN_HEAVY_LANDING);
            if (!check_fall_damage(m, ACT_HARD_BACKWARD_GROUND_KB)) {
                m->particleFlags |= PARTICLE_MIST_CIRCLE | PARTICLE_HORIZONTAL_STAR;
                set_mario_action(m, EMS_ACT_SPIN_POUND_LAND, 0);
            }
        }
        set_camera_shake_from_hit(SHAKE_GROUND_POUND);
    } else if (stepResult == AIR_STEP_HIT_WALL) {
        mario_set_forward_vel(m, -16.0f);
        if (m->vel[1] > 0.0f)
            m->vel[1] = 0.0f;
        m->particleFlags |= PARTICLE_VERTICAL_STAR;
        set_mario_action(m, ACT_BACKWARD_AIR_KB, 0);
    }

    sSpareFloat += 0x3053;
    if (sSpareFloat > 0x10000)
        sSpareFloat -= 0x10000;
    if (sSpareFloat < -0x10000)
        sSpareFloat += 0x10000;
    m->marioObj->header.gfx.angle[1] += (s16)(sSpareFloat * spinFactor);

    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_spin_pound_land(struct MarioState* m) {
    m->actionState = 1;

    if (m->actionTimer <= 8) {
        if (m->input & INPUT_STOMPED)
            return drop_and_set_mario_action(m, ACT_SHOCKWAVE_BOUNCE, 0);
        if (m->input & INPUT_OFF_FLOOR)
            return set_mario_action(m, ACT_FREEFALL, 0);
        if (m->input & INPUT_ABOVE_SLIDE)
            return set_mario_action(m, ACT_BUTT_SLIDE, 0);
        if (m->input & INPUT_A_PRESSED)
            return set_jumping_action(m, EMS_ACT_GROUND_POUND_JUMP, 0);
        if (m->controller->buttonPressed & R_TRIG) {
            mario_set_forward_vel(m, 60.0f);
            play_sound(SOUND_ACTION_SPIN, m->marioObj->header.gfx.cameraToObject);
            return set_mario_action(m, EMS_ACT_ROLL, 0);
        }
        stationary_ground_step(m);
        set_mario_animation(m, MARIO_ANIM_LAND_FROM_DOUBLE_JUMP);
    } else {
        if (m->input & INPUT_STOMPED)
            return set_mario_action(m, ACT_SHOCKWAVE_BOUNCE, 0);
        if (m->input & (INPUT_NONZERO_ANALOG | INPUT_A_PRESSED | INPUT_OFF_FLOOR | INPUT_ABOVE_SLIDE))
            return check_common_action_exits(m);
        stopping_step(m, MARIO_ANIM_LAND_FROM_DOUBLE_JUMP, ACT_IDLE);
    }

    m->actionTimer++;
    return 0;
}

static s32 ems_act_ground_pound_jump(struct MarioState* m) {
    if (m->actionTimer == 0) {
        m->vel[1] = 65.0f;
        sSpareFloat = 0.0f;
    } else if (m->actionTimer == 1) {
        play_sound(SOUND_ACTION_SPIN, m->marioObj->header.gfx.cameraToObject);
    }

    if (check_kick_or_dive_in_air(m)) {
        m->marioObj->header.gfx.angle[1] += (s16)sSpareFloat;
        return TRUE;
    }
    if (m->input & INPUT_Z_PRESSED) {
        m->marioObj->header.gfx.angle[1] += (s16)sSpareFloat;
        return set_mario_action(m, ACT_GROUND_POUND, 0);
    }
    if (m->input & INPUT_ANALOG_SPIN)
        return set_mario_action(m, EMS_ACT_SPIN_JUMP, 1);

    play_mario_sound(m, SOUND_ACTION_TERRAIN_JUMP, SOUND_MARIO_YAHOO);
    common_air_action_step(m, ACT_JUMP_LAND, MARIO_ANIM_SINGLE_JUMP, AIR_STEP_CHECK_LEDGE_GRAB | AIR_STEP_CHECK_HANG);

    sSpareFloat += (65536.0f - sSpareFloat) / 5.0f;
    m->marioObj->header.gfx.angle[1] -= (s16)sSpareFloat;

    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_roll(struct MarioState* m) {
    if (m->actionTimer == 0) {
        if (m->prevAction != EMS_ACT_ROLL_AIR) {
            sSpareFloat = 0.0f;
            sSpareInt = 0;
        }
    } else if (m->actionTimer >= ROLL_CANCEL_LOCKOUT_TIME || m->actionArg == 1) {
        if (!(m->input & INPUT_Z_DOWN))
            return set_mario_action(m, ACT_WALKING, 0);
    }

    if (m->input & INPUT_B_PRESSED) {
        queue_rumble_data(5, 80);
        return set_jumping_action(m, ACT_FORWARD_ROLLOUT, 0);
    }
    if (m->input & INPUT_A_PRESSED)
        return set_jumping_action(m, ACT_LONG_JUMP, 0);

    if ((m->controller->buttonPressed & R_TRIG) && m->actionTimer > 0) {
        m->vel[1] = 19.0f;
        play_mario_sound(m, SOUND_ACTION_TERRAIN_JUMP, 0);
        if (sSpareInt >= BOOST_LOCKOUT_TIME) {
            sSpareInt = 0;
            if (m->forwardVel < MAX_NORMAL_ROLL_SPEED) {
                f32 newVel = m->forwardVel + ROLL_BOOST_GAIN;
                mario_set_forward_vel(m, newVel < MAX_NORMAL_ROLL_SPEED ? newVel : MAX_NORMAL_ROLL_SPEED);
            }
            m->particleFlags |= PARTICLE_HORIZONTAL_STAR;
            play_sound(SOUND_ACTION_SPIN, m->marioObj->header.gfx.cameraToObject);
        }
        return set_mario_action(m, EMS_ACT_ROLL_AIR, m->actionArg);
    }

    set_mario_animation(m, MARIO_ANIM_FORWARD_SPINNING);

    {
        f32 oldSpeed, newSpeed;
        f32 angleChange = (m->intendedMag / 32.0f) * 0.6f;
        f32 sideward = sins(m->intendedYaw - m->slideYaw);
        f32 modX = m->slideVelZ * angleChange * sideward * 0.05f;
        f32 modZ = m->slideVelX * angleChange * sideward * 0.05f;

        oldSpeed = sqrtf(m->slideVelX * m->slideVelX + m->slideVelZ * m->slideVelZ);
        m->slideVelX += modX;
        m->slideVelZ -= modZ;
        newSpeed = sqrtf(m->slideVelX * m->slideVelX + m->slideVelZ * m->slideVelZ);

        if (oldSpeed > 0.0f && newSpeed > 0.0f) {
            m->slideVelX = m->slideVelX * oldSpeed / newSpeed;
            m->slideVelZ = m->slideVelZ * oldSpeed / newSpeed;
        }

        update_sliding_angle(m, 4.0f, 0.994f);

        if (!mario_floor_is_slope(m) && m->forwardVel * m->forwardVel < 10.0f * 10.0f) {
            mario_set_forward_vel(m, 0.0f);
            return set_mario_action(m, ACT_CROUCH_SLIDE, 0);
        }
    }

    common_slide_action(m, ACT_CROUCH_SLIDE, EMS_ACT_ROLL_AIR, MARIO_ANIM_FORWARD_SPINNING);

    sSpareFloat += 0x80 * m->forwardVel;
    if (sSpareFloat > 0x10000)
        sSpareFloat -= 0x10000;
    set_anim_to_frame(m, (s16)(10 * sSpareFloat / 0x10000));

    sSpareInt++;
    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_roll_air(struct MarioState* m) {
    if (m->actionTimer == 0) {
        if (m->prevAction != EMS_ACT_ROLL) {
            sSpareFloat = 0.0f;
            sSpareInt = 0;
        }
    }

    if (!(m->input & INPUT_Z_DOWN) && m->actionTimer >= ROLL_AIR_CANCEL_LOCKOUT)
        return set_mario_action(m, ACT_FREEFALL, 0);

    set_mario_animation(m, MARIO_ANIM_FORWARD_SPINNING);

    switch (perform_air_step(m, 0)) {
        case AIR_STEP_LANDED:
            if (!check_fall_damage_or_get_stuck(m, ACT_HARD_BACKWARD_GROUND_KB)) {
                play_sound_and_spawn_particles(m, SOUND_ACTION_TERRAIN_STEP, 0);
                return set_mario_action(m, EMS_ACT_ROLL, m->actionArg);
            }
            break;
        case AIR_STEP_HIT_WALL:
            mario_bonk_reflection(m, FALSE);
            m->faceAngle[1] += 0x8000;
            if (m->vel[1] > 0.0f)
                m->vel[1] = 0.0f;
            m->particleFlags |= PARTICLE_VERTICAL_STAR;
            return set_mario_action(m, ACT_BACKWARD_AIR_KB, 0);
    }

    sSpareFloat += 0x80 * m->forwardVel;
    if (sSpareFloat > 0x10000)
        sSpareFloat -= 0x10000;
    set_anim_to_frame(m, (s16)(10 * sSpareFloat / 0x10000));

    sSpareInt++;
    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_wall_slide(struct MarioState* m) {
    if (m->actionTimer == 0)
        m->vel[1] = 0.0f;

    if (m->input & INPUT_A_PRESSED) {
        m->vel[1] = 52.0f;
        return set_mario_action(m, ACT_WALL_KICK_AIR, 0);
    }

    // pre-cap so post-gravity stays near -15 (apply_gravity adds ~1.4/frame)
    if (m->vel[1] < -13.6f)
        m->vel[1] = -13.6f;

    mario_set_forward_vel(m, -1.0f);
    m->particleFlags |= PARTICLE_DUST;
    play_sound(SOUND_MOVING_TERRAIN_SLIDE + m->terrainSoundAddend, m->marioObj->header.gfx.cameraToObject);
    set_mario_animation(m, MARIO_ANIM_START_WALLKICK);

    switch (perform_air_step(m, 0)) {
        case AIR_STEP_LANDED:
            mario_set_forward_vel(m, 0.0f);
            if (!check_fall_damage_or_get_stuck(m, ACT_HARD_BACKWARD_GROUND_KB))
                return set_mario_action(m, ACT_FREEFALL_LAND, 0);
            break;
    }

    if (m->wall == NULL) {
        mario_set_forward_vel(m, 0.0f);
        return set_mario_action(m, ACT_FREEFALL, 0);
    }

    if (m->vel[1] < -15.0f)
        m->vel[1] = -15.0f;

    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_ledge_parkour(struct MarioState* m) {
    s16 animFrame;

    set_mario_animation(m, MARIO_ANIM_SLIDEFLIP);
    animFrame = m->marioObj->header.gfx.animInfo.animFrame;

    if (m->actionTimer == 0)
        play_sound(SOUND_MARIO_HAHA_2, m->marioObj->header.gfx.cameraToObject);
    else if (m->actionTimer == 1)
        play_sound(SOUND_ACTION_SIDE_FLIP_UNK, m->marioObj->header.gfx.cameraToObject);

    update_air_without_turn(m);

    switch (perform_air_step(m, AIR_STEP_CHECK_LEDGE_GRAB)) {
        case AIR_STEP_NONE:
            if (animFrame < 15)
                animFrame += 2;
            else if (animFrame > 23)
                animFrame = 23;
            else
                animFrame++;
            set_anim_to_frame(m, animFrame);
            m->marioObj->header.gfx.angle[1] += 0x8000;
            break;
        case AIR_STEP_LANDED:
            m->marioObj->header.gfx.angle[1] += 0x8000;
            set_mario_action(m, ACT_FREEFALL_LAND_STOP, 0);
            play_mario_landing_sound(m, SOUND_ACTION_TERRAIN_LANDING);
            break;
        case AIR_STEP_HIT_WALL:
            m->marioObj->header.gfx.angle[1] += 0x8000;
            mario_set_forward_vel(m, 0.0f);
            break;
        case AIR_STEP_HIT_LAVA_WALL:
            m->marioObj->header.gfx.angle[1] += 0x8000;
            lava_boost_on_wall(m);
            break;
    }

    m->actionTimer++;
    return FALSE;
}

static s32 ems_act_water_gp(struct MarioState* m) {
#define GP_STROKE_SPEED 27.0f
#define GP_HOLD_TIMER 30

    u32 stepResult;

    if (m->actionTimer == 0) {
        if (m->actionArg == 1) {
            play_sound(SOUND_ACTION_UNKNOWN430, m->marioObj->header.gfx.cameraToObject);
            if (m->peakHeight - m->pos[1] > 1150.0f)
                play_sound(SOUND_MARIO_HAHA_2, m->marioObj->header.gfx.cameraToObject);
            m->particleFlags |= PARTICLE_WATER_SPLASH;
        }
        m->actionState = m->actionArg;
    } else if (m->actionTimer == 1) {
        play_sound(SOUND_ACTION_SWIM, m->marioObj->header.gfx.cameraToObject);
    }

    if (m->actionState == 0) {
        m->faceAngle[0] = 0;
        m->faceAngle[2] = 0;
        set_mario_animation(m, MARIO_ANIM_START_GROUND_POUND);
        if (m->actionTimer == 0) {
            m->vel[1] = 0.0f;
            mario_set_forward_vel(m, 0.0f);
            play_sound(SOUND_ACTION_SPIN, m->marioObj->header.gfx.cameraToObject);
        }
        m->actionTimer++;
        if (m->actionTimer >= m->marioObj->header.gfx.animInfo.curAnim->loopEnd + 4) {
            play_sound(SOUND_ACTION_SWIM_FAST, m->marioObj->header.gfx.cameraToObject);
            m->vel[1] = -45.0f;
            m->actionState = 1;
        }
        if (m->input & INPUT_A_PRESSED) {
            mario_set_forward_vel(m, GP_STROKE_SPEED);
            m->vel[1] = 0.0f;
            return set_mario_action(m, EMS_ACT_WATER_GP_STROKE, 0);
        }
        stepResult = perform_water_step(m);
    } else {
        Vec3f nextPos;

        set_mario_animation(m, MARIO_ANIM_GROUND_POUND);
        m->particleFlags |= PARTICLE_PLUNGE_BUBBLE;

        nextPos[0] = m->pos[0] + m->vel[0];
        nextPos[1] = m->pos[1] + m->vel[1];
        nextPos[2] = m->pos[2] + m->vel[2];

        stepResult = perform_water_full_step(m, nextPos);

        vec3f_copy(m->marioObj->header.gfx.pos, m->pos);
        vec3s_set(m->marioObj->header.gfx.angle, -m->faceAngle[0], m->faceAngle[1], m->faceAngle[2]);

        if (stepResult == WATER_STEP_HIT_FLOOR) {
            play_mario_heavy_landing_sound(m, SOUND_ACTION_TERRAIN_HEAVY_LANDING);
            m->particleFlags |= PARTICLE_MIST_CIRCLE | PARTICLE_HORIZONTAL_STAR;
            set_mario_action(m, EMS_ACT_WATER_GP_LAND, 0);
            set_camera_shake_from_hit(SHAKE_GROUND_POUND);
        } else {
            if (m->input & INPUT_A_PRESSED) {
                mario_set_forward_vel(m, GP_STROKE_SPEED);
                m->vel[1] = 0.0f;
                return set_mario_action(m, EMS_ACT_WATER_GP_STROKE, 0);
            }
            m->vel[1] = approach_f32(m->vel[1], 0.0f, 2.0f, 2.0f);
            mario_set_forward_vel(m, 0.0f);
            if (m->actionTimer >= GP_HOLD_TIMER || m->vel[1] >= 0.0f)
                set_mario_action(m, ACT_WATER_ACTION_END, 0);
        }
        m->actionTimer++;
    }

    return FALSE;
}

static s32 ems_act_water_gp_land(struct MarioState* m) {
#define WGPJ_VEL 40.0f

    m->actionState = 1;

    if (m->input & INPUT_OFF_FLOOR)
        return set_mario_action(m, ACT_WATER_IDLE, 0);
    if (m->input & INPUT_A_PRESSED) {
        m->vel[1] = WGPJ_VEL;
        play_sound(SOUND_ACTION_SWIM_FAST, m->marioObj->header.gfx.cameraToObject);
        return set_mario_action(m, EMS_ACT_WATER_GP_JUMP, 0);
    }

    m->vel[1] = 0.0f;
    m->pos[1] = m->floorHeight;
    mario_set_forward_vel(m, 0.0f);

    vec3f_copy(m->marioObj->header.gfx.pos, m->pos);
    vec3s_set(m->marioObj->header.gfx.angle, 0, m->faceAngle[1], 0);

    set_mario_animation(m, MARIO_ANIM_GROUND_POUND_LANDING);
    if (is_anim_at_end(m))
        return set_mario_action(m, ACT_SWIMMING_END, 0);

    perform_water_step(m);
    return 0;
}

static s32 ems_act_water_gp_stroke(struct MarioState* m) {
#define GPS_TIMER 20
#define GPS_DECAY 0.3f

    u32 stepResult;

    set_mario_animation(m, MARIO_ANIM_SWIM_PART1);

    if (m->actionTimer == 0)
        play_sound(SOUND_ACTION_SWIM_FAST, m->marioObj->header.gfx.cameraToObject);

    stepResult = perform_water_step(m);
    if (stepResult == WATER_STEP_HIT_WALL)
        return set_mario_action(m, ACT_BACKWARD_WATER_KB, 0);
    if (m->actionTimer >= GPS_TIMER)
        return set_mario_action(m, (m->input & INPUT_A_DOWN) ? ACT_FLUTTER_KICK : ACT_SWIMMING_END, 0);

    mario_set_forward_vel(m, approach_f32(m->forwardVel, 0.0f, GPS_DECAY, GPS_DECAY));
    set_swimming_at_surface_particles(m, PARTICLE_WAVE_TRAIL);

    m->actionTimer++;
    return 0;
}

static s32 ems_act_water_gp_jump(struct MarioState* m) {
#define GPJUMP_TIMER 20
#define GPJUMP_DECAY 1.4f

    Vec3f nextPos;
    Vec3f step;
    u32 stepResult;

    set_mario_animation(m, MARIO_ANIM_SINGLE_JUMP);
    m->particleFlags |= PARTICLE_PLUNGE_BUBBLE;

    if (m->actionTimer == 0)
        sSpareFloat = 0.0f;

    vec3f_copy(step, m->vel);
    apply_water_current(m, step);

    nextPos[0] = m->pos[0] + step[0];
    nextPos[1] = m->pos[1] + step[1];
    nextPos[2] = m->pos[2] + step[2];

    stepResult = perform_water_full_step(m, nextPos);

    vec3f_copy(m->marioObj->header.gfx.pos, m->pos);
    vec3s_set(m->marioObj->header.gfx.angle, -m->faceAngle[0], m->faceAngle[1], m->faceAngle[2]);

    if (m->pos[1] > m->waterLevel - 80)
        return set_mario_action(m, ACT_WATER_JUMP, 0);

    if (m->actionTimer >= GPJUMP_TIMER) {
        mario_set_forward_vel(m, m->vel[1]);
        m->faceAngle[0] = 0x3EFF;
        return set_mario_action(m, (m->input & INPUT_A_DOWN) ? ACT_FLUTTER_KICK : ACT_SWIMMING_END, 0);
    }

    mario_set_forward_vel(m, 0.0f);
    m->vel[1] = approach_f32(m->vel[1], 0.0f, GPJUMP_DECAY, GPJUMP_DECAY);

    set_swimming_at_surface_particles(m, PARTICLE_WAVE_TRAIL);

    sSpareFloat += (65536.0f - sSpareFloat) / 5.0f;
    m->marioObj->header.gfx.angle[1] -= (s16)sSpareFloat;

    m->actionTimer++;
    return 0;
}

static int ems_preempt_airborne_spin_jump(struct MarioState* m) {
    if ((m->input & INPUT_ANALOG_SPIN) && m->squishTimer == 0 && m->quicksandDepth < 1.0f &&
        !(m->input & INPUT_Z_PRESSED)) {
        set_mario_action(m, EMS_ACT_SPIN_JUMP, 1);
        return 1;
    }
    return 0;
}

static int ems_preempt_gp_land(struct MarioState* m) {
    if (m->input & INPUT_ABOVE_SLIDE)
        return 0;
    if (m->input & INPUT_A_PRESSED) {
        set_jumping_action(m, EMS_ACT_GROUND_POUND_JUMP, 0);
        return 1;
    }
    if (m->controller->buttonPressed & R_TRIG) {
        mario_set_forward_vel(m, 60.0f);
        play_sound(SOUND_ACTION_SPIN, m->marioObj->header.gfx.cameraToObject);
        set_mario_action(m, EMS_ACT_ROLL, 0);
        return 1;
    }
    return 0;
}

static int ems_preempt_gp_airborne(struct MarioState* m) {
    if (m->input & INPUT_B_PRESSED) {
        mario_set_forward_vel(m, 10.0f);
        m->vel[1] = 35.0f;
        set_mario_action(m, ACT_DIVE, 0);
        return 1;
    }
    return 0;
}

static int ems_preempt_twirling(struct MarioState* m) {
    if (m->vel[1] < 0.0f && (m->input & INPUT_Z_PRESSED)) {
        set_mario_action(m, EMS_ACT_SPIN_POUND, 0);
        return 1;
    }
    return 0;
}

static int ems_preempt_crouch_start_roll(struct MarioState* m, f32 entrySpeed) {
    if (m->controller->buttonPressed & R_TRIG) {
        m->vel[1] = 19.0f;
        mario_set_forward_vel(m, entrySpeed);
        play_mario_sound(m, SOUND_ACTION_TERRAIN_JUMP, 0);
        play_sound(SOUND_ACTION_SPIN, m->marioObj->header.gfx.cameraToObject);
        set_mario_action(m, EMS_ACT_ROLL_AIR, 0);
        return 1;
    }
    return 0;
}

static int ems_preempt_dive_slide(struct MarioState* m) {
    if (m->input & INPUT_ABOVE_SLIDE)
        return 0;
    if ((m->input & INPUT_Z_DOWN) && m->actionTimer == 0)
        return set_mario_action(m, EMS_ACT_ROLL, 1);
    if (m->input & INPUT_B_PRESSED) {
        m->vel[1] = 21.0f;
        return set_mario_action(m, ACT_DIVE, 1);
    }
    return 0;
}

static int ems_preempt_long_jump_land(struct MarioState* m) {
    if ((m->input & INPUT_Z_DOWN) && m->forwardVel > 15.0f && m->actionTimer == 0) {
        play_mario_landing_sound_once(m, SOUND_ACTION_TERRAIN_LANDING);
        set_mario_action(m, EMS_ACT_ROLL, 1);
        return 1;
    }
    return 0;
}

static int ems_preempt_swimming_z(struct MarioState* m) {
    if (m->input & INPUT_Z_PRESSED) {
        set_mario_action(m, EMS_ACT_WATER_GP, 0);
        return 1;
    }
    return 0;
}

static int ems_preempt_ledge_grab(struct MarioState* m) {
    if (m->actionTimer == 0)
        sLedgeEntryVel = m->forwardVel;
    if (m->actionTimer < 4 && (m->input & INPUT_B_PRESSED) && sLedgeEntryVel >= 31.0f) {
        if (m->ceilHeight - m->floorHeight >= 160.0f) {
            mario_set_forward_vel(m, sLedgeEntryVel + 5.0f);
            m->vel[1] = 25.0f;
            queue_rumble_data(5, 80);
            set_mario_action(m, EMS_ACT_LEDGE_PARKOUR, 0);
            return 1;
        }
    }
    return 0;
}

static void OnExecuteAction(IEvent* event) {
    struct MarioState* m = gMarioState;
    PlayerExecuteAction* ev = (PlayerExecuteAction*)event;

    if (m == NULL || m->marioObj == NULL)
        return;

    ems_update_spin(m);

    if (ems_is_custom_action(m->action)) {
        s32 result = 0;
        switch (m->action) {
            case EMS_ACT_SPIN_JUMP:
                result = ems_act_spin_jump(m);
                break;
            case EMS_ACT_SPIN_POUND:
                result = ems_act_spin_pound(m);
                break;
            case EMS_ACT_SPIN_POUND_LAND:
                result = ems_act_spin_pound_land(m);
                break;
            case EMS_ACT_GROUND_POUND_JUMP:
                result = ems_act_ground_pound_jump(m);
                break;
            case EMS_ACT_ROLL:
                result = ems_act_roll(m);
                break;
            case EMS_ACT_ROLL_AIR:
                result = ems_act_roll_air(m);
                break;
            case EMS_ACT_WALL_SLIDE:
                result = ems_act_wall_slide(m);
                break;
            case EMS_ACT_LEDGE_PARKOUR:
                result = ems_act_ledge_parkour(m);
                break;
            case EMS_ACT_WATER_GP:
                result = ems_act_water_gp(m);
                break;
            case EMS_ACT_WATER_GP_LAND:
                result = ems_act_water_gp_land(m);
                break;
            case EMS_ACT_WATER_GP_STROKE:
                result = ems_act_water_gp_stroke(m);
                break;
            case EMS_ACT_WATER_GP_JUMP:
                result = ems_act_water_gp_jump(m);
                break;
        }
        *ev->result = result;
        event->Cancelled = 1;
        return;
    }

    switch (m->action) {
        case ACT_JUMP:
        case ACT_DOUBLE_JUMP:
        case ACT_BACKFLIP:
        case ACT_SIDE_FLIP:
        case ACT_WALL_KICK_AIR:
            if (ems_preempt_airborne_spin_jump(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_TWIRLING:
            if (ems_preempt_twirling(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_GROUND_POUND:
            if (ems_preempt_gp_airborne(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_GROUND_POUND_LAND:
            if (ems_preempt_gp_land(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_CROUCHING:
            if (ems_preempt_crouch_start_roll(m, 32.0f)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_CROUCH_SLIDE:
            if (ems_preempt_crouch_start_roll(m, m->forwardVel > 32.0f ? m->forwardVel : 32.0f)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_DIVE_SLIDE:
            if (ems_preempt_dive_slide(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_LONG_JUMP_LAND:
            if (ems_preempt_long_jump_land(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_LEDGE_GRAB:
            if (ems_preempt_ledge_grab(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
        case ACT_WATER_IDLE:
        case ACT_WATER_ACTION_END:
        case ACT_BREASTSTROKE:
        case ACT_SWIMMING_END:
        case ACT_FLUTTER_KICK:
            if (ems_preempt_swimming_z(m)) {
                *ev->result = TRUE;
                event->Cancelled = 1;
            }
            break;
    }
}

static void OnSetAction(IEvent* event) {
    PlayerSetAction* ev = (PlayerSetAction*)event;
    struct MarioState* m;

    if (sInRedirect)
        return;
    m = ev->m;

    if (ev->action == ACT_WATER_PLUNGE && m->action == ACT_GROUND_POUND) {
        event->Cancelled = 1;
        sInRedirect = 1;
        set_mario_action(m, EMS_ACT_WATER_GP, 1);
        sInRedirect = 0;
        return;
    }

    if (ev->action == ACT_SOFT_BONK && m->action == ACT_AIR_HIT_WALL) {
        event->Cancelled = 1;
        sInRedirect = 1;
        m->faceAngle[1] += 0x8000;
        set_mario_action(m, EMS_ACT_WALL_SLIDE, 0);
        sInRedirect = 0;
        return;
    }

    if (!(m->action & ACT_FLAG_AIR) && m->squishTimer == 0 && (m->input & INPUT_ANALOG_SPIN) &&
        !(m->input & INPUT_ABOVE_SLIDE)) {
        u32 newAction = 0;
        switch (ev->action) {
            case ACT_JUMP:
            case ACT_DOUBLE_JUMP:
            case ACT_TRIPLE_JUMP:
            case ACT_FLYING_TRIPLE_JUMP:
            case ACT_SIDE_FLIP:
                newAction = EMS_ACT_SPIN_JUMP;
                break;
        }
        if (newAction) {
            event->Cancelled = 1;
            sInRedirect = 1;
            set_mario_action(m, newAction, 0);
            sInRedirect = 0;
            return;
        }
    }
}

MOD_INIT() {
    for (int i = 0; i < ANGLE_QUEUE_SIZE; i++) {
        sAngleQueue[i] = 0;
    }
    gExecActionListenerID = REGISTER_LISTENER(PlayerExecuteAction, EVENT_PRIORITY_HIGH, OnExecuteAction);
    gSetActionListenerID = REGISTER_LISTENER(PlayerSetAction, EVENT_PRIORITY_HIGH, OnSetAction);
}

MOD_EXIT() {
    UNREGISTER_LISTENER(PlayerExecuteAction, gExecActionListenerID);
    UNREGISTER_LISTENER(PlayerSetAction, gSetActionListenerID);
}
