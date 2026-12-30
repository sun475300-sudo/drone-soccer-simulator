#include "HUDReadability.h"
#include <array>
#include <iostream>
#include <limits>
#include <string>
#include <cmath>

int main()
{
    int Checks=0,Failures=0;
    const auto Check=[&](bool Ok,const char* Name)
    {++Checks;if(!Ok){++Failures;std::cerr<<"FAIL "<<Name<<"\n";}};
    using ImperialHUDReadability::ClockSeconds;
    using ImperialHUDReadability::FlightHints;
    using ImperialHUDReadability::SelectFlightHints;
    using ImperialHUDReadability::RosterRow;
    using ImperialHUDReadability::SelectRosterRow;
    using ImperialHUDReadability::RecordingHint;
    using ImperialHUDReadability::SelectRecordingHint;
    Check(SelectRecordingHint(false,false)==RecordingHint::Start,"F6 starts an idle log");
    Check(SelectRecordingHint(true,false)==RecordingHint::Stop,"F6 stops an active log");
    Check(SelectRecordingHint(false,true)==RecordingHint::Retry,"failed log offers retry");
    Check(SelectRecordingHint(true,true)==RecordingHint::Retry,"write error supersedes active indicator");
    for(bool Armed:{false,true})
    {
        Check(SelectFlightHints(false,false,false,true,Armed)==FlightHints::Practice,"practice fleet shortcuts");
        Check(SelectFlightHints(false,false,false,false,Armed)==FlightHints::ManualMatch,"manual match hides fleet shortcuts");
        for(bool Active:{false,true})
            for(bool Landing:{false,true})
                Check(SelectFlightHints(true,Active,Landing,true,Armed)==FlightHints::ViewOnly,"read-only hides pilot shortcuts");
    }
    Check(SelectFlightHints(false,true,false,true,false)==FlightHints::AIArm,"AI starts with low-throttle arm and R");
    Check(SelectFlightHints(false,true,false,true,true)==FlightHints::AIPractice,"R stops AI only");
    Check(SelectFlightHints(false,true,true,true,true)==FlightHints::AILanding,"manual landing reminder without R");
    Check(SelectFlightHints(false,true,true,true,false)==FlightHints::AIWait,"disarmed player waits for AI landing");
    const auto CheckRoster=[&](int First,int Count,const char* Rows)
    {
        for(int Id=0;Id<10;++Id)
        {
            const auto Expected=Rows[Id]=='P'?RosterRow::Participant:RosterRow::Bench;
            Check(SelectRosterRow(true,Id,First,Count)==Expected,"only IW-01 and AI opponents participate");
            Check(SelectRosterRow(false,Id,First,Count)==RosterRow::Selectable,"roster unlocks after landing");
        }
    };
    CheckRoster(5,3,"P----PPP--");
    CheckRoster(5,4,"P----PPPP-");
    CheckRoster(6,3,"P-----PPP-");
    CheckRoster(6,4,"P-----PPPP");
    for(double Seconds:std::array<double,5>{.000001,.25,.949997332,.999999,1.})
        Check(ClockSeconds(Seconds,true)==1,"countdown stays positive until the whistle");
    for(double Seconds:std::array<double,5>{0.,1.,10.,60.,180.})
        Check(ClockSeconds(Seconds,true)==Seconds&&ClockSeconds(Seconds,false)==Seconds,"whole seconds unchanged");
    Check(ClockSeconds(59.999,true)==60&&ClockSeconds(59.999,false)==59,"minute rollover");
    Check(ClockSeconds(179.95,true)==180&&ClockSeconds(179.95,false)==179,"duel countdown vs practice elapsed");
    Check(ClockSeconds(.95,false)==0,"first second of elapsed time");
    for(double Bad:std::array<double,3>{-1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()})
        Check(ClockSeconds(Bad,true)==0&&ClockSeconds(Bad,false)==0,"invalid clock fallback");
    Check(ClockSeconds(std::numeric_limits<double>::max(),false)==std::numeric_limits<int>::max(),"clock overflow");
    // Verify the viewport pixel contract across actual small/native/large canvases.
    for(float Scale:std::array<float,7>{.4f,.6f,.72f,.8f,1.f,1.08f,1.5f})
        for(float Requested:std::array<float,8>{9,10,11,12,13,16,24,43})
        {
            const float Actual=ImperialHUDReadability::LogicalTextSize(Requested,Scale);
            Check(Actual*Scale>=9.999f,"minimum10viewportpixels");
            Check(Actual>=Requested,"neverreduceoriginalsize");
            if(Requested*Scale>=10.f)Check(Actual==Requested,"retainreadableoriginalsize");
        }
    for(float Bad:std::array<float,4>{0,-1,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
    {
        Check(ImperialHUDReadability::LogicalTextSize(12,Bad)==12,"invalidscalefallback");
        Check(ImperialHUDReadability::LogicalTextSize(Bad,.5f)==20,"invalidsizefallback");
    }
    const std::u16string Name=u"Roll \U0001F681 \uC870\uC885\uAE30";
    std::size_t Length=Name.size();
    int Removed=0;
    while(Length)
    {
        const std::size_t Previous=ImperialHUDReadability::PreviousCodePointLength(Name.c_str(),Length);
        Check(Previous<Length,"truncationmustprogress");
        Check(Previous==0||Name[Previous-1]<0xd800||Name[Previous-1]>0xdbff,"nohighsurrogatetail");
        Length=Previous;++Removed;
    }
    Check(Removed==10,"unicodecodepointcount");
    Check(ImperialHUDReadability::PreviousCodePointLength(u"",0)==0,"empty");
    Check(ImperialHUDReadability::PreviousCodePointLength(u"\U0001F681",2)==0,"wholeemoji");
    Check(ImperialHUDReadability::PreviousCodePointLength(u"A\U0001F681",3)==1,"emojiwithprefix");
    Check(ImperialHUDReadability::PreviousCodePointLength(u"\U0001F681A",3)==2,"latinwithprefix");
    std::cout<<"hud_readability_checks="<<Checks<<" failures="<<Failures<<"\n";
    return Failures?1:0;
}
