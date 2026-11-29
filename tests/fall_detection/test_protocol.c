#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wire.h"
#include "radio_history.h"
#include "radio_exchange.h"
int main(void)
{
    uint8_t fall[BG_RADIO_FRAME_SIZE],ack[BG_RADIO_FRAME_SIZE];
    bg_radio_frame_encode(fall,BG_RADIO_POSSIBLE_FALL,1,77);
    assert(fall[3]==9 && bg_radio_frame_valid(fall,sizeof(fall)));
    assert(!bg_radio_frame_valid(fall,sizeof(fall)-1));
    struct bg_radio_history h={0};
    assert(!bg_radio_history_seen(&h,fall)); assert(bg_radio_history_seen(&h,fall));
    fall[3]=BG_RADIO_SOS; assert(!bg_radio_history_seen(&h,fall)); /* distinct event */
    fall[3]=BG_RADIO_POSSIBLE_FALL;
    fall[10]=3; /* same tag/type/sequence after reboot, new session */
    assert(!bg_radio_history_seen(&h,fall)); assert(bg_radio_history_seen(&h,fall));
    struct bg_radio_exchange e={0};
    bg_radio_exchange_start(&e,fall,0,100,10);
    assert(bg_radio_exchange_next(&e,0)==BG_EXCHANGE_SEND);
    bg_radio_exchange_sent(&e,0);
    bg_radio_frame_encode(ack,BG_RADIO_ACK,1,77);
    assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack))); /* untyped ACK refused */
    ack[5]=BG_RADIO_SOS; assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack)));
    ack[5]=BG_RADIO_POSSIBLE_FALL; ack[4]=2; assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack)));
    ack[4]=1; assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack)));
    ack[10]=3; assert(bg_radio_exchange_accept(&e,ack,sizeof(ack)) && !e.active);
    bg_radio_exchange_start(&e,fall,0,100,10);
    for(unsigned i=0;i<3;++i) {
        unsigned start=i*110;
        assert(bg_radio_exchange_next(&e,start)==BG_EXCHANGE_SEND);
        bg_radio_exchange_sent(&e,start);
        assert(e.frame[6]==77);
        enum bg_radio_exchange_action a=bg_radio_exchange_next(&e,start+100);
        assert(a==(i==2?BG_EXCHANGE_EXHAUSTED:BG_EXCHANGE_WAIT));
    }
    struct bg_position_frame in = {.tag=1,.session=0x1203,.sequence=77,.age_s=2,
        .latitude_e7=400000000,.longitude_e7=-750000000};
    struct bg_position_frame out;
    uint8_t location[BG_INCIDENT_POSITION_FRAME_SIZE];
    bg_incident_position_encode(location,&in);
    assert(bg_incident_position_decode(location,sizeof(location),&out));
    assert(out.tag==in.tag && out.session==in.session && out.sequence==in.sequence);
    assert(out.age_s==in.age_s && out.latitude_e7==in.latitude_e7 && out.longitude_e7==in.longitude_e7);
    assert(!bg_position_decode(location,BG_POSITION_FRAME_SIZE,&out));
    assert(!bg_incident_position_decode(location,BG_POSITION_FRAME_SIZE,&out));
    /* WIFI_WINDOW: minutes in byte 9 (1..60), typed ACK only. */
    uint8_t win[BG_RADIO_FRAME_SIZE];
    bg_radio_frame_encode(win,BG_RADIO_WIFI_WINDOW,2,500);
    assert(win[3]==11 && !bg_radio_frame_valid(win,sizeof(win))); /* 0 minutes */
    win[9]=30; assert(bg_radio_frame_valid(win,sizeof(win)));
    win[9]=61; assert(!bg_radio_frame_valid(win,sizeof(win)));
    win[9]=30;
    bg_radio_exchange_start(&e,win,0,100,10);
    assert(bg_radio_exchange_next(&e,0)==BG_EXCHANGE_SEND);
    bg_radio_exchange_sent(&e,0);
    memcpy(ack,win,sizeof(ack)); ack[3]=BG_RADIO_ACK; ack[5]=0;
    assert(bg_radio_frame_valid(ack,sizeof(ack)));
    assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack))); /* untyped ACK refused */
    ack[5]=BG_RADIO_GATHER; assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack)));
    ack[5]=BG_RADIO_WIFI_WINDOW; assert(bg_radio_exchange_accept(&e,ack,sizeof(ack)) && !e.active);
    puts("possible-fall protocol, ACK, session deduplication and incident GPS: PASS");
    puts("WIFI_WINDOW frame and typed ACK: PASS");
}
