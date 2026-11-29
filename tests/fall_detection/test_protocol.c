#include <assert.h>
#include <stdio.h>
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
    struct bg_radio_exchange e={0};
    bg_radio_exchange_start(&e,fall,0,100,10);
    assert(bg_radio_exchange_next(&e,0)==BG_EXCHANGE_SEND);
    bg_radio_exchange_sent(&e,0);
    bg_radio_frame_encode(ack,BG_RADIO_ACK,1,77);
    assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack))); /* untyped ACK refused */
    ack[5]=BG_RADIO_SOS; assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack)));
    ack[5]=BG_RADIO_POSSIBLE_FALL; ack[4]=2; assert(!bg_radio_exchange_accept(&e,ack,sizeof(ack)));
    ack[4]=1; assert(bg_radio_exchange_accept(&e,ack,sizeof(ack)) && !e.active);
    bg_radio_exchange_start(&e,fall,0,100,10);
    for(unsigned i=0;i<3;++i) {
        unsigned start=i*110;
        assert(bg_radio_exchange_next(&e,start)==BG_EXCHANGE_SEND);
        bg_radio_exchange_sent(&e,start);
        assert(e.frame[6]==77);
        enum bg_radio_exchange_action a=bg_radio_exchange_next(&e,start+100);
        assert(a==(i==2?BG_EXCHANGE_EXHAUSTED:BG_EXCHANGE_WAIT));
    }
    puts("possible-fall protocol, ACK, retries and deduplication: PASS");
}
