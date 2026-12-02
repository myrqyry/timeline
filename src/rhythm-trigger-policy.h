#pragma once
// Shared optional JKPS event consumer contract (v1).
namespace mqr {
class RhythmGate {
    int state_=0, mode_=-1;
public:
    bool accept(int state,int mode,bool connected){
        if(!connected||state<1||state>7||mode< -1||mode>3)return false;
        if(state==state_&&mode==mode_)return false;
        state_=state;mode_=mode;return true;
    }
    void reset(){state_=0;mode_=-1;}
};
}
