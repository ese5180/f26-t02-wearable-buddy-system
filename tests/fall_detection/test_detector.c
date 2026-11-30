/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "imu_detection.h"
#include "imu_lsm6dso_fifo.h"

static struct bg_fall_detector d;
static uint64_t t;
static enum bg_fall_decision feed(int a, int gyro)
{
    struct bg_fall_sample s = {.time_ms=t, .accel_mg={0,0,a}, .gyro_mrad_s={gyro,0,0}};
    t += 10;
    return bg_fall_update(&d, &s);
}
static void run(unsigned ms, int a, int gyro)
{ for (unsigned i=0;i<ms;i+=10) { feed(a,gyro); } }
/* Rule tests use fixed thresholds (the original 600 mg / 50 ms / 150 mg / 20 dps)
 * so they test the logic, not whatever the tuned defaults are. */
static struct bg_fall_config rules_config(void)
{
    struct bg_fall_config c = bg_fall_default_config();
    c.low_mg = 600; c.cue_ms = 50; c.still_band_mg = 150; c.still_dps = 20;
    return c;
}
static void init(void)
{ struct bg_fall_config c=rules_config(); bg_fall_init(&d,&c); t=0; run(2100,1000,0); }
static void test_rules(void)
{
    init(); run(60000,1000,0); assert(!d.candidates);
    feed(3000,0); run(4100,1000,0);
    assert(d.result.decision==BG_FALL_NO_CUE && d.rejected==1);
    init(); run(80,300,0); feed(3000,0); run(4100,1000,0);
    assert(d.accepted==1 && d.result.low_cue && !d.result.rotation_cue);
    run(1000,3000,4000); assert(d.candidates==1); /* cooldown */
    init(); run(80,1000,4000); feed(3000,0); run(4100,1000,0);
    assert(d.accepted==1 && d.result.rotation_cue && !d.result.low_cue);
    init(); feed(3000,0); run(80,1000,4000); run(4100,1000,0);
    assert(d.accepted==1); /* rotation after impact */
    init(); feed(3000,0); run(600,1000,0); run(100,1000,4000); run(3500,1000,0);
    assert(!d.accepted && d.result.decision==BG_FALL_NO_CUE); /* late rotation */
    init(); run(40,300,0); feed(3000,0); run(4100,1000,0);
    assert(!d.accepted); /* cue too short */
    init(); run(80,300,0); run(1100,1000,0); feed(3000,0); run(4100,1000,0);
    assert(!d.accepted); /* old cue */
    init(); run(80,300,0); feed(3000,0); run(4100,1000,1000);
    assert(d.result.decision==BG_FALL_NOT_STILL);
    init(); run(80,300,0); feed(3000,0);
    for(unsigned i=0;i<16;++i) { run(180,1000,0); run(20,2000,0); }
    assert(!d.accepted); /* disconnected quiet samples cannot accumulate */
    init(); run(80,300,0); feed(3000,0); run(3700,1000,0); run(400,1700,900);
    assert(d.result.decision==BG_FALL_NOT_STILL); /* motion resumed before the deadline */
    init(); run(80,300,0); feed(3000,0); t+=100;
    assert(feed(1000,0)==BG_FALL_INVALID_DATA); run(1000,1000,0);
    assert(!d.accepted && d.state==BG_FALL_WARMUP && d.invalid==1);
    init(); feed(3000,4000); bg_fall_invalidate(&d);
    assert(d.result.decision==BG_FALL_INVALID_DATA && d.rejected==1);
    init(); t-=20; assert(feed(1000,0)==BG_FALL_INVALID_DATA);
    /* A 50 ms cue is inclusive (six observations spaced 10 ms apart). */
    init(); run(60,300,0); feed(3000,0); run(4100,1000,0); assert(d.accepted==1);
    /* Rotation alone and continued vigorous activity do not become a fall. */
    init(); run(10000,1000,5000); assert(!d.candidates && !d.accepted);
    /* An accepted event is emitted once, even with continued quiet samples. */
    init(); run(80,300,0); feed(3000,0); run(10000,1000,0);
    assert(d.accepted==1 && d.candidates==1 && d.state==BG_FALL_MONITORING);
    /* Same logic above 32-bit uptime rollover. */
    init(); bg_fall_init(&d,&d.config); t=(uint64_t)UINT32_MAX-1000;
    run(2200,1000,0); run(80,300,0); feed(3000,0); run(4100,1000,0); assert(d.accepted==1);
    /* 2.5g is inclusive, below it cannot trigger. */
    init(); feed(2499,0); assert(!d.candidates); feed(2500,0); assert(d.candidates==1);
}
static void test_cue_window(void)
{
    /* The full 50 ms cue must fit in the second before the impact. */
    init();
    run(60,300,0);
    run(940,1000,0);
    feed(3000,0);
    run(4100,1000,0);
    assert(d.accepted == 1);

    init();
    run(60,300,0);
    run(950,1000,0);
    feed(3000,0);
    run(4100,1000,0);
    assert(d.result.decision == BG_FALL_NO_CUE);

    /* A brief new run must not hide an earlier valid rotation cue. */
    init();
    run(60,1000,4000);
    run(100,1000,0);
    run(20,1000,4000);
    feed(3000,0);
    run(4100,1000,0);
    assert(d.accepted == 1 && d.result.rotation_cue);
}
static void test_tuned_defaults(void)
{
    /* 1.6.26 wrist defaults: 0.8 g / 30 ms cue, +/-250 mg and 30 dps stillness;
       1.6.28: decided 4 s after the last impact (box tumbling ~1 s after landing). */
    struct bg_fall_config c = bg_fall_default_config();
    assert(c.impact_mg == 2500 && c.post_ms == 4000 && c.low_mg == 800 && c.cue_ms == 30 &&
           c.still_band_mg == 250 && c.still_dps == 30 && c.require_cue);
    /* A 0.7 g dip for 40 ms (missed by the old rules) now supports the impact. */
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    run(40,700,0); feed(3000,0); run(4100,1000,0);
    assert(d.accepted==1 && d.result.low_cue);
    /* Lying still with small hand tremor (+200 mg, 25 dps) still counts as still. */
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    run(40,700,0); feed(3000,0); run(4100,1200,436);
    assert(d.accepted==1);
    /* A bare slap with no dip and no rotation is still rejected. */
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    feed(5000,0); run(4100,1000,0);
    assert(d.result.decision==BG_FALL_NO_CUE);
}
static void test_bench_profile(void)
{
    /* Desk test profile: a light 1.2 g tap, no cue, still for 1 s -> accepted at +3 s. */
    struct bg_fall_config c = bg_fall_test_config();
    assert(!c.require_cue && c.impact_mg == 1200 && c.post_ms == 3000);
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    feed(1199,0); run(2100,1000,0); assert(!d.candidates);
    feed(1200,0); run(2990,1000,0); assert(!d.accepted); run(20,1000,0);
    assert(d.accepted==1 && !d.result.low_cue && !d.result.rotation_cue);
    /* Still required: handling it after the tap is NOT_STILL. */
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    feed(1500,0);
    { /* handled for 13 s: restarts stop 10 s after the first impact, then NOT_STILL */
        enum bg_fall_decision first = BG_FALL_NONE; uint8_t restarts = 0;
        for (unsigned i = 0; i < 1500 && first == BG_FALL_NONE; ++i) {
            restarts = d.result.reanchors; first = feed(1300,600);
        }
        assert(first==BG_FALL_NOT_STILL && !d.accepted && restarts>10 && t<2100+13200);
    }
    /* The same tap does nothing in the normal profile. */
    init(); feed(1200,0); run(4100,1000,0); assert(!d.candidates);
    /* Normal profile still needs a cue after a hard impact. */
    init(); feed(3000,0); run(4100,1000,0); assert(d.result.decision==BG_FALL_NO_CUE);
}
static void test_last_impact(void)
{
    /* Bench, 2026-11-29 23:09:34: a 1.5 g pick-up opened the window, the real drop
     * (free fall, 8 g) landed 1.4 s later. Judge after the last impact. */
    struct bg_fall_config c = bg_fall_test_config();
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    feed(1500,0); run(1300,1050,600); run(100,200,0); feed(8000,0); run(3100,1000,0);
    assert(d.accepted==1 && d.result.reanchors==1 && d.result.peak_mg==8000);
    /* Bench 23:23:45: landed 2.9 g, tumbled ~1 s, then lay still. Decided at +3 s
     * (test) / +4 s (normal) so the tumble no longer makes it NOT_STILL. */
    bg_fall_init(&d,&c); t=0; run(2100,1000,0);
    run(200,1000,2000); feed(2900,0); run(1050,1000,2600); run(2000,1000,0);
    assert(d.accepted==1);
    init(); run(80,300,0); feed(2900,0); run(1050,1000,2600); run(3000,1000,0);
    assert(d.accepted==1);
    /* Normal profile: knees then hip; the second, later impact decides. */
    init(); run(80,300,0); feed(3000,0); run(700,1300,1500); feed(4000,0); run(4100,1000,0);
    assert(d.accepted==1 && d.result.reanchors==1);
    /* A rejection no longer starts a cooldown: a fall 1 s later is detected. */
    init(); feed(3000,0); run(4100,1000,0); assert(d.result.decision==BG_FALL_NO_CUE);
    run(1000,1000,0); run(80,300,0); feed(3000,0); run(4100,1000,0);
    assert(d.accepted==1 && d.candidates==2);
    /* After an accepted fall the cooldown still prevents a double report. */
    run(500,1000,0); feed(3000,0); assert(d.candidates==2);
}
static void word(uint8_t w[7],unsigned tag,unsigned slot,uint32_t v)
{ for(unsigned i=0;i<7;++i)w[i]=0; w[0]=(tag<<3)|(slot<<1); for(unsigned i=0;i<4;++i)w[i+1]=(v>>(8*i)); }
static void test_fifo(void)
{
    struct bg_fifo_decoder f; struct bg_fall_sample s; uint8_t w[7];
    bg_fifo_decoder_init(&f,100);
    word(w,4,0,0xffffff00); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,2,0,4098); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,1,0,1000); assert(bg_fifo_decode(&f,w,&s)==1);
    assert(s.time_ms==100 && s.accel_mg[0]==999 && s.gyro_mrad_s[0]==610);
    word(w,1,1,0); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,2,1,0); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,4,1,0x81); assert(bg_fifo_decode(&f,w,&s)==1); /* timestamp wraps */
    assert(s.time_ms==109);
    word(w,2,3,0); assert(bg_fifo_decode(&f,w,&s)==-EPIPE); /* missing slot */
    bg_fifo_decoder_init(&f,0); word(w,1,0,0); assert(bg_fifo_decode(&f,w,&s)==0);
    assert(bg_fifo_decode(&f,w,&s)<0); /* duplicate gyro */
    /* Counter wraps every four slots, unlike the 32-bit timestamp. */
    bg_fifo_decoder_init(&f,0);
    for(unsigned i=0;i<8;++i) {
        word(w,1,i%4,0); assert(bg_fifo_decode(&f,w,&s)==0);
        word(w,4,i%4,i*385); assert(bg_fifo_decode(&f,w,&s)==0);
        word(w,2,i%4,0); assert(bg_fifo_decode(&f,w,&s)==1);
    }
    word(w,1,0,0); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,2,0,0); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,4,0,8*385+1000); assert(bg_fifo_decode(&f,w,&s)==-EPIPE);
    bg_fifo_decoder_init(&f,0); word(w,9,0,0); assert(bg_fifo_decode(&f,w,&s)<0);
    bg_fifo_decoder_init(&f,0); word(w,2,0,0x7fff); assert(bg_fifo_decode(&f,w,&s)<0);
    bg_fifo_decoder_init(&f,0); word(w,2,0,0); assert(bg_fifo_decode(&f,w,&s)==0);
    word(w,1,1,0); assert(bg_fifo_decode(&f,w,&s)<0); /* incomplete pair */
}
int main(void) {test_rules();test_cue_window();test_tuned_defaults();test_bench_profile();test_last_impact();test_fifo();puts("detector and FIFO decoding: PASS");}
