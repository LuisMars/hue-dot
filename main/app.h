// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "hue.h"

#define HUE_DOT_DISPLAY_NAME "Hue Dot"

typedef enum { LOAD, SCAN, LINK, REFRESH, WRITE, FAVORITE, SCENES, RECALL, COLOR, ACKNOWLEDGE, FORGET } Action;
typedef struct {
    Action action;
    int choice;
    Target target;
    Tone tone;
    int brightness;
    SceneCommand command;
    int speed;
} Job;

#define MAX_BRIDGES 6
typedef struct {
    Result result;
    char ids[MAX_BRIDGES][17];
    int count;
    bool paired, notice;
    Catalog catalog; // receiver owns items on successful discovery
} Answer;

typedef enum { PREV, NEXT, BRIGHTER, DARKER, POWER, BACK } Key;
void ui_start(void);
void ui_tick(void);
void ui_key(Key key);
void ui_answer(Answer answer);
void submit(Job job);
Answer process(Job job);
