#pragma once

#if defined(_WIN32) || defined(__CYGWIN__)
    #define HM_API __declspec(dllexport)
#else
    #define HM_API __attribute__((visibility("default")))
#endif

#define MOD_INIT HM_API void ModInit
#define MOD_EXIT HM_API void ModExit

extern void* ScriptGetFunction(const char* module, const char* function);

#define CALL_FUNC(mod, func, ...) ((func##Func)ScriptGetFunction(mod, func##Symbol))(__VA_ARGS__)

// STD-Replacements
#define malloc(size) GameEngine_Malloc(size)
#define free(ptr) GameEngine_Free(ptr)

s32 check_fall_damage(struct MarioState* m, u32 hardFallAction);
s32 check_fall_damage_or_get_stuck(struct MarioState* m, u32 hardFallAction);
s32 check_kick_or_dive_in_air(struct MarioState* m);
s32 should_get_stuck_in_ground(struct MarioState* m);
void lava_boost_on_wall(struct MarioState* m);
void update_air_without_turn(struct MarioState* m);
u32 common_air_action_step(struct MarioState* m, u32 landAction, s32 animation, u32 stepArg);
void update_sliding_angle(struct MarioState* m, f32 accel, f32 lossFactor);
void common_slide_action(struct MarioState* m, u32 endAction, u32 airAction, s32 animation);
s32 landing_step(struct MarioState* m, s32 anim, u32 action);
s32 analog_stick_held_back(struct MarioState* m);
u32 perform_water_step(struct MarioState* m);
u32 perform_water_full_step(struct MarioState* m, Vec3f nextPos);
void apply_water_current(struct MarioState* m, Vec3f step);
void set_swimming_at_surface_particles(struct MarioState* m, u32 particleFlag);

#define EMS_ACT_SPIN_JUMP 0x0100088Bu
#define EMS_ACT_SPIN_POUND 0x0080088Fu
#define EMS_ACT_SPIN_POUND_LAND 0x00800237u
#define EMS_ACT_GROUND_POUND_JUMP 0x01000884u
#define EMS_ACT_ROLL 0x0004045Bu
#define EMS_ACT_ROLL_AIR 0x010008BAu
#define EMS_ACT_WALL_SLIDE 0x01000CBFu
#define EMS_ACT_LEDGE_PARKOUR 0x0000089Du
#define EMS_ACT_WATER_GP 0x308024C9u
#define EMS_ACT_WATER_GP_LAND 0x300024CAu
#define EMS_ACT_WATER_GP_STROKE 0x300024CBu
#define EMS_ACT_WATER_GP_JUMP 0x300024CCu

#define INPUT_ANALOG_SPIN 0x1000

#define MAX_NORMAL_ROLL_SPEED 50.0f
#define ROLL_BOOST_GAIN 10.0f
#define ROLL_CANCEL_LOCKOUT_TIME 10
#define BOOST_LOCKOUT_TIME 20
#define ROLL_AIR_CANCEL_LOCKOUT 15

#define ANGLE_QUEUE_SIZE 9
#define SPIN_TIMER_INPUT 4