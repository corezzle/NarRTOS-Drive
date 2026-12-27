/** @file can_rate_policy.cpp  (bkz. header) */
#include "can_rate_policy.h"

static const uint32_t SIRA[] = { 500, 250, 125, 1000 };
#define ADET ((uint8_t)(sizeof(SIRA) / sizeof(SIRA[0])))

bool can_rate_valid(uint32_t k)
{
    for (uint8_t i = 0; i < ADET; i++) if (SIRA[i] == k) return true;
    return false;
}

/* step 0 = son bilinen hız; 1..3 = SIRA'nın geri kalanı */
static uint32_t rate_at(const can_rate_policy_t* p, uint8_t step)
{
    if (step == 0) return p->saved;
    for (uint8_t i = 0; i < ADET; i++) {
        if (SIRA[i] == p->saved) continue;
        if (--step == 0) return SIRA[i];
    }
    return p->saved;
}

void can_rate_init(can_rate_policy_t* p, uint32_t saved_kbps, uint32_t now_ms, uint32_t rx)
{
    p->saved  = can_rate_valid(saved_kbps) ? saved_kbps : 250;
    p->kbps   = p->saved;
    p->step   = 0;
    p->locked = false;
    can_rate_switched(p, now_ms, rx);
}

void can_rate_switched(can_rate_policy_t* p, uint32_t now_ms, uint32_t rx)
{
    p->t0_ms = p->t_last_ms = now_ms;
    p->rx0   = p->rx_last   = rx;
}

can_rate_action_t can_rate_step(can_rate_policy_t* p, uint32_t now_ms, uint32_t rx)
{
    if (rx != p->rx_last) { p->rx_last = rx; p->t_last_ms = now_ms; }

    if (p->locked) {
        if (now_ms - p->t_last_ms < CAN_RATE_SILENCE_MS) return CAN_RATE_NONE;
        /* Hat sustu. Hız hâlâ doğru olabilir: önce aynı hızda bir tur daha bekle. */
        p->locked = false;
        p->step   = 0;
        can_rate_switched(p, now_ms, rx);
        return CAN_RATE_NONE;
    }

    if (rx - p->rx0 >= CAN_RATE_MIN_FRAMES) {
        bool yeni = (p->kbps != p->saved);
        p->locked = true;
        p->saved  = p->kbps;
        p->step   = 0;
        return yeni ? CAN_RATE_LOCKED_NEW : CAN_RATE_LOCKED;
    }
    if (now_ms - p->t0_ms < CAN_RATE_DWELL_MS) return CAN_RATE_NONE;

    p->step = (uint8_t)((p->step + 1) % ADET);
    p->kbps = rate_at(p, p->step);
    return CAN_RATE_SWITCH;
}
