/* SPDX-License-Identifier: Apache-2.0 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include "fall_detection.h"
int main(int argc, char **argv)
{
    struct bg_fall_config c=bg_fall_default_config();
    uint32_t *fields[]={&c.pre_ms,&c.post_ms,&c.impact_mg,&c.low_mg,&c.cue_ms,&c.rotation_dps,
        &c.settling_ms,&c.still_ms,&c.still_band_mg,&c.still_dps,&c.cooldown_ms};
    if(argc!=1 && argc!=12 && argc!=13) return 2;
    if(argc>=12)for(unsigned i=0;i<11;++i)*fields[i]=(uint32_t)strtoul(argv[i+1],NULL,10);
    if(argc==13)c.require_cue=strtoul(argv[12],NULL,10)!=0; /* test-profile dumps */
    if(c.still_band_mg>=1000 || !c.pre_ms || c.post_ms<c.settling_ms+c.still_ms) return 2;
    struct bg_fall_detector d; bg_fall_init(&d,&c);
    char line[256]; unsigned n=0;
    while(fgets(line,sizeof(line),stdin)) {
        struct bg_fall_sample s; int v[6];
        if(sscanf(line,"%" SCNu64 ",%d,%d,%d,%d,%d,%d",&s.time_ms,&v[0],&v[1],&v[2],&v[3],&v[4],&v[5])!=7) return 3;
        for(unsigned i=0;i<6;++i) if(v[i]<INT16_MIN || v[i]>INT16_MAX)return 3;
        for(unsigned i=0;i<3;++i) {s.accel_mg[i]=v[i];s.gyro_mrad_s[i]=v[i+3];}
        enum bg_fall_decision r=bg_fall_update(&d,&s); ++n;
        if(r!=BG_FALL_NONE)printf("{\"time_ms\":%" PRIu64 ",\"decision\":\"%s\",\"peak_mg\":%u,\"still_ms\":%u}\n",s.time_ms,bg_fall_decision_name(r),d.result.peak_mg,d.result.still_ms);
    }
    printf("{\"samples\":%u,\"candidates\":%u,\"accepted\":%u,\"rejected\":%u,\"invalid\":%u}\n",n,d.candidates,d.accepted,d.rejected,d.invalid);
    return 0;
}
