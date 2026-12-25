#pragma once
#include <stddef.h>
#include <stdint.h>

int mm2_proto_enabled(void);
/* 0 Mega Man, 1 Proto Man, 2 Bass: the character this seat draws as. */
int mm2_proto_character(void);
int mm2_char_art_loaded(int character);
int mm2_proto_available(void);
void mm2_proto_start_as(int character);
/* Solo character sets: a bit per MM2_CHAR_*. Select rotates inside the set. */
enum { MM2_SET_MEGA_PROTO = 3, MM2_SET_MEGA_BASS = 5, MM2_SET_PROTO_BASS = 6, MM2_SET_ALL = 7 };
int mm2_proto_characters_parse(const char *name);   /* 0: unknown name */
void mm2_proto_set_characters(int set);
void mm2_proto_solo_choice(int *start,int *set);
void mm2_proto_settings(uint8_t out[5]);
int mm2_proto_source_hash(uint8_t out[32]);
int mm2_proto_composing(void);
int mm2_proto_teleporting(void);
int mm2_proto_dispatch(void);
int mm2_proto_death_particle(int slot);
uint32_t mm2_proto_effect_color(int palette, int index);
int mm2_proto_load(const char *sheet, char *why, size_t cap);
void mm2_proto_set(int enabled, int mode);
void mm2_proto_register(void);
int mm2_proto_draw(void);
int mm2_proto_extra(int obj, int rel);
int mm2_proto_shot_available(void);
int mm2_proto_muzzle_y(int native_offset);
int mm2_proto_json(char *out, int cap);
uint32_t mm2_proto_color(int palette, int index);
uint32_t mm2_proto_color_for(int palette, int index, int weapon, int charge);
uint32_t mm2_char_color_values(int character,int palette,int index,int weapon,int charge,uint32_t outline,uint32_t light,uint32_t accent);
uint32_t mm2_char_head_color(int character,int palette,int index,int weapon,int charge,uint32_t outline,uint32_t light,uint32_t accent);
uint32_t mm2_char_pickup_color(int character,int index,int weapon,uint32_t outline,uint32_t light,uint32_t accent);
uint32_t mm2_char_effect_color(int character,int palette,int index);
int mm2_proto_pickup_flags(int obj);
int mm2_proto_pickup_seat(int obj);
void mm2_proto_forget_drop(int obj);
int mm2_proto_item_draw(void);
void mm2_sprites_mark_pickup(int part,int flags,int seat);
void mm2_char_life_icon(int character,uint32_t *out,int W,int H,int left,int top,uint32_t background);
int mm2_charge_counter_for(int seat);
const struct CycHostExtras *mm2_proto_extras(void);
void mm2_sprites_mark_character(int part,int key);
int mm2_proto_tile_pixel(int key,int row,int bit);
void mm2_sprites_character_overflow(int obj);
int mm2_sprites_character_extra(int rel, int y, int tile, int attr, int obj);
void mm2_ws_refresh(void);
int mm2_charge_kind(int slot);
int mm2_charge_counter(void);
int mm2_charge_extra(int slot, int rel);
void mm2_charge_cancel(void);
int mm2_slide_cancel_for_switch(void);
