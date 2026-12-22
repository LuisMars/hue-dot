// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "kscreen.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

KODE_APP_MANIFEST(HUE_DOT_DISPLAY_NAME, "tools");

enum { RENDER = MAX_SIG, POLL };

typedef struct {
    QActive super;
    kscreen_t screen;
    QTimeEvt poll;
} Remote;

static Remote remote;
static QEvtPtr events[2 * KQP_AO_QUEUE_LEN];
static StackType_t stack[KQP_AO_STACK_BYTES / sizeof(StackType_t)];
static QueueHandle_t jobs, answers;

void submit(Job job)
{
    // One outstanding operation. app_main owns all blocking network calls.
    BaseType_t sent = xQueueSend(jobs, &job, 0);
    configASSERT(sent == pdTRUE);
}

static QState running(Remote *me, const QEvt *e)
{
    switch (e->sig) {
    case Q_ENTRY_SIG:
        ui_start();
        ui_tick();
        QTimeEvt_armX(&me->poll, KQP_TICKS_PER_MS(40), 0);
        break;
    case POLL: {
        Answer a;
        if (xQueueReceive(answers, &a, 0) == pdTRUE) {
            ui_answer(a);
            if (a.result == OK && a.paired) kode_sys_haptic_play_buzz(25, 30);
        }
        ui_tick();
        QTimeEvt_armX(&me->poll, KQP_TICKS_PER_MS(40), 0);
        break;
    }
    case RENDER: kscreen_tick(&me->screen); break;
    case TOUCH_EVT_SIG: kscreen_touch(&me->screen, (const TouchEvt *)e); break;
    case DISPLAY_REPAINT_SIG: kscreen_repaint(&me->screen); break;
    case DISPLAY_PARK_SIG: kscreen_park(&me->screen, ((const DisplayParkEvt *)e)->seq); break;
    case POWER_CRITICAL_SIG: kscreen_critical(&me->screen, (const PowerCriticalEvt *)e); break;
    case BUTTON_EVT_SIG: {
        static const Key keys[] = {
            [KODE_SYS_BUTTON_UP] = BRIGHTER, [KODE_SYS_BUTTON_DOWN] = DARKER,
            [KODE_SYS_BUTTON_LEFT] = PREV, [KODE_SYS_BUTTON_RIGHT] = NEXT,
            [KODE_SYS_BUTTON_TOP] = POWER, [KODE_SYS_BUTTON_BOT] = BACK
        };
        const ButtonEvt *btn = (const ButtonEvt *)e;
        if (btn->pressed && (unsigned)btn->id < Q_DIM(keys)) ui_key(keys[btn->id]);
        break;
    }
    default: return Q_SUPER(&QHsm_top);
    }
    return Q_HANDLED();
}

static QState opening(Remote *me, const QEvt *e)
{
    if (e->sig == DISPLAY_STATE_SIG &&
        kscreen_open(&me->screen, (const DisplayStateEvt *)e) == KODE_OK)
        return Q_TRAN(&running);
    return Q_SUPER(&QHsm_top);
}

static QState initial(Remote *me, const void *par)
{
    (void)par;
    QActive_subscribe(&me->super, BUTTON_EVT_SIG);
    kscreen_start(&me->screen);
    return Q_TRAN(&opening);
}

void app_main(void)
{
    kode_init();
    jobs = xQueueCreate(1, sizeof(Job));
    answers = xQueueCreate(1, sizeof(Answer));
    configASSERT(jobs && answers);
    QActive_ctor(&remote.super, Q_STATE_CAST(&initial));
    kscreen_ctor(&remote.screen, &remote.super, (enum_t)RENDER);
    QTimeEvt_ctorX(&remote.poll, &remote.super, (enum_t)POLL, 0U);
    QActive_setAttr(&remote.super, TASK_NAME_ATTR, "hue");
    QACTIVE_START(&remote.super, KODE_PRIO_USER_GUI, events, Q_DIM(events),
                  stack, sizeof(stack), NULL);
    for (;;) {
        Job job;
        if (xQueueReceive(jobs, &job, portMAX_DELAY) == pdTRUE) {
            Answer a = process(job);
            xQueueSend(answers, &a, portMAX_DELAY);
        }
    }
}
