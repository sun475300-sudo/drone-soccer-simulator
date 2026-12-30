#include "DroneSoccerRules.h"
#include <algorithm>
#include <cmath>

namespace drone_soccer
{
namespace
{
constexpr double Epsilon=1e-9;
bool ValidTeam(int team) { return team==0 || team==1; }
Vec3 Interpolate(Vec3 a,Vec3 b,double t)
{
    return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t};
}
bool Finite(Vec3 p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
double RadialSquared(Vec3 p)
{
    const double z=p.z-RuleProfileFIDA40::GoalHeight;
    return p.y*p.y+z*z;
}
bool Fits(Vec3 p,double allowance=0)
{
    const double clearance=RuleProfileFIDA40::GoalInnerRadius-RuleProfileFIDA40::BallRadius+allowance;
    return RadialSquared(p)<clearance*clearance-Epsilon;
}
// Clip a reverse movement to the part overlapping the hoop, then test its nearest point to the axis.
bool EntersOpening(Vec3 from,Vec3 to,double a,double b,double extent)
{
    const double start=std::max(0.0,(a-extent)/(a-b));
    const double end=std::min(1.0,(a+extent)/(a-b));
    if(start>end)return false;
    const double dy=to.y-from.y,dz=to.z-from.z,length2=dy*dy+dz*dz;
    const double projection=from.y*dy+(from.z-RuleProfileFIDA40::GoalHeight)*dz;
    const double t=length2>0?std::clamp(-projection/length2,start,end):start;
    return Fits(Interpolate(from,to,t));
}
// The whole ball goes through the opening if it fits where the hoop is. In front of and behind the hoop its
// centre may be further out: half of the recorded passages rub along the rim first, up to 4 mm into it.
bool ClearSegment(Vec3 from,Vec3 to,double a,double b)
{
    constexpr double extent=RuleProfileFIDA40::GoalThickness*0.5,contact=.01;
    if(std::max(a,b)<-extent||std::min(a,b)>extent)return true;
    if(std::abs(b-a)<Epsilon)return Fits(from,contact)&&Fits(to,contact);
    double t0=(-extent-a)/(b-a),t1=(extent-a)/(b-a);
    if(t0>t1)std::swap(t0,t1);
    t0=std::clamp(t0,0.0,1.0);t1=std::clamp(t1,0.0,1.0);
    return Fits(Interpolate(from,to,t0),contact)&&Fits(Interpolate(from,to,t1),contact);
}
}
MatchRules::MatchRules(){Reset();}
std::array<GoalFrame,2> NominalGoalFrames(){std::array<GoalFrame,2> G{};G[0].center={-6.5,0,3};G[1].center={6.5,0,3};return G;}
void MatchRules::ClearTransits(){for(auto& drone:transits)for(auto& ring:drone)ring=Transit{};}
void MatchRules::Reset()
{
    previous={};previousGoals=NominalGoalFrames();active.fill(true);previousActive={};scores={};penalties={};wins={};offside={};
    phase=Phase::Practice;currentSet=0;remaining=0;havePrevious=false;ClearTransits();
}
void MatchRules::StartPractice(){Reset();}
void MatchRules::StartMatch(){Reset();phase=Phase::Ready;currentSet=1;remaining=RuleProfileFIDA40::ReadySeconds;}
void MatchRules::SetActive(int id,bool value)
{
    if(id<0||id>=10)return;
    active[id]=value;
    if(!value)ResetMotion(id);
}
void MatchRules::ResetMotion(int id)
{
    if(id<0||id>=10)return;
    // A teleport or roster gap breaks continuity for this aircraft alone.
    previousActive[id]=false;transits[id]={};
}
int MatchRules::Score(int team)const{return ValidTeam(team)?scores[team]:0;}
bool MatchRules::IsOffside(int team)const{return ValidTeam(team)&&offside[team];}
int MatchRules::Penalties(int team)const{return ValidTeam(team)?penalties[team]:0;}
int MatchRules::SetWins(int team)const{return ValidTeam(team)?wins[team]:0;}
void MatchRules::AdvanceClock(double dt)
{
    // A match contains at most three sets; twelve transitions cover even a huge dt.
    for(int transitions=0;transitions<12&&dt>0;++transitions)
    {
        if(phase==Phase::Practice||phase==Phase::Finished)return;
        const double consumed=std::min(dt,remaining);
        remaining=std::max(0.0,remaining-consumed);dt-=consumed;
        if(remaining>Epsilon)return;
        ClearTransits();
        if(phase==Phase::Ready){phase=Phase::Playing;remaining=RuleProfileFIDA40::SetSeconds;}
        else if(phase==Phase::Playing)
        {
            if(scores[0]>scores[1])++wins[0];else if(scores[1]>scores[0])++wins[1];
            if(wins[0]>=2||wins[1]>=2||currentSet>=3){phase=Phase::Finished;remaining=0;}
            else{phase=Phase::Break;remaining=RuleProfileFIDA40::BreakSeconds;}
        }
        else if(phase==Phase::Break)
        {
            ++currentSet;scores={};offside={};active.fill(true);
            phase=Phase::Ready;remaining=RuleProfileFIDA40::ReadySeconds;
        }
    }
}
void MatchRules::ProcessMotion(int id,int attackingTeam,Vec3 from,Vec3 to,bool bodyMoved)
{
    const double sign=attackingTeam==0?1.0:-1.0;
    const double goal=sign*RuleProfileFIDA40::GoalX;
    const double a=sign*(from.x-goal),b=sign*(to.x-goal);
    // Treat exact contact as outside the passage, even after interpolating a
    // whistle against the accumulated clock. Use the same boundary on both faces.
    constexpr double extent=RuleProfileFIDA40::GoalThickness*0.5+RuleProfileFIDA40::BallRadius-Epsilon;
    Transit& transit=transits[id][attackingTeam];
    const bool ownRing=id/5!=attackingTeam;
    if(transit.direction==0)
    {
        if(a<=-extent&&b>-extent){transit.direction=1;transit.clear=true;}
        else if(a>=extent&&b<extent){transit.direction=-1;transit.clear=true;}
    }
    if(transit.direction==0)return;
    if(ownRing&&transit.direction==-1&&!transit.penalized&&bodyMoved&&a-b>Epsilon&&EntersOpening(from,to,a,b,extent))
    {
        ++penalties[id/5];
        transit.penalized=true;
    }
    transit.clear=transit.clear&&ClearSegment(from,to,a,b);
    const bool complete=transit.direction==1?b>=extent:b<=-extent;
    const bool withdrew=transit.direction==1?b<=-extent:b>=extent;
    if(complete)
    {
        if(bodyMoved&&transit.clear&&!ownRing&&(id==0||id==5))
        {
            const int team=id/5;
            if(transit.direction==1)
            {
                if(!offside[team])++scores[team];
                else ++penalties[team];
            }
            offside[team]=true;
        }
        transit=Transit{};
    }
    else if(withdrew)transit=Transit{};
}
bool MatchRules::TeamRetreated(int team,const std::array<Vec3,10>& positions,double fraction) const
{
    // Intersect the times when each active cage is strictly inside its own half.
    const double home=team==0?-1.0:1.0;
    constexpr double boundary=RuleProfileFIDA40::BallRadius+Epsilon;
    double entered=0,left=1;
    bool continuous=true,allHomeAtEnd=true;
    for(int id=team*5;id<team*5+5;++id)if(active[id])
    {
        const double a=home*previous[id].x-boundary;
        const double b=home*Interpolate(previous[id],positions[id],fraction).x-boundary;
        if(b<=0)allHomeAtEnd=false;
        if(!previousActive[id]){continuous=false;continue;}
        if(a<=0&&b<=0)return false;
        if(a<=0)entered=std::max(entered,a/(a-b));
        if(b<=0)left=std::min(left,a/(a-b));
    }
    // After a roster gap only the new observation can establish a retreat.
    return continuous?entered<left:(fraction==1&&allHomeAtEnd);
}
void MatchRules::Update(const std::array<Vec3,10>& positions,double dt)
{Update(positions,dt,NominalGoalFrames());}
void MatchRules::Update(const std::array<Vec3,10>& positions,double dt,const std::array<GoalFrame,2>& goals)
{UpdateMotion(positions,dt,goals,1.);}
double MatchRules::UpdateTimedPractice(const std::array<Vec3,10>& positions,double dt,const std::array<GoalFrame,2>& goals,double elapsed)
{
    if(phase!=Phase::Practice||!std::isfinite(dt)||dt<=0||!std::isfinite(elapsed)||elapsed<0)return elapsed;
    const double limit=RuleProfileFIDA40::SetSeconds;
    if(elapsed>=limit)return limit;
    // The samples span the full frame. Clip both the aircraft and moving rings at the same instant.
    const double fraction=std::min(1.,(limit-elapsed)/dt);
    UpdateMotion(positions,dt,goals,fraction);
    if(fraction<1.)ClearTransits();
    return std::min(limit,elapsed+dt);
}
void MatchRules::UpdateMotion(const std::array<Vec3,10>& positions,double dt,const std::array<GoalFrame,2>& goals,double practiceFraction)
{
    if(!std::isfinite(dt)||dt<=0)return;
    for(const Vec3 p:positions)if(!Finite(p))
    {
        havePrevious=false;ClearTransits();return;
    }
    const auto Dot=[](Vec3 A,Vec3 B){return A.x*B.x+A.y*B.y+A.z*B.z;};
    const auto Sub=[](Vec3 A,Vec3 B){return Vec3{A.x-B.x,A.y-B.y,A.z-B.z};};
    const auto Unit=[&](Vec3 V,Vec3 Fallback){const double L=std::sqrt(Dot(V,V));return L>1e-8?Vec3{V.x/L,V.y/L,V.z/L}:Fallback;};
    const auto Cross=[](Vec3 A,Vec3 B){return Vec3{A.y*B.z-A.z*B.y,A.z*B.x-A.x*B.z,A.x*B.y-A.y*B.x};};
    for(const auto& G:goals)
    {
        if(!Finite(G.center)||!Finite(G.normal)||!Finite(G.side)||!Finite(G.up)||
            std::abs(Dot(G.normal,G.normal)-1)>1e-4||std::abs(Dot(G.side,G.side)-1)>1e-4||std::abs(Dot(G.up,G.up)-1)>1e-4||
            std::abs(Dot(G.normal,G.side))>1e-4||Dot(Cross(G.normal,G.side),G.up)<.9999)
        {havePrevious=false;ClearTransits();AdvanceClock(dt);return;}
    }
    const auto Canonical=[&](Vec3 P,const GoalFrame& G,int Index){const Vec3 D=Sub(P,G.center);return Vec3{(Index==0?-6.5:6.5)+Dot(D,G.normal),Dot(D,G.side),3+Dot(D,G.up)};};
    const auto FrameAt=[&](const GoalFrame& Start,const GoalFrame& End,double t)
    {
        GoalFrame frame;
        frame.center=Interpolate(Start.center,End.center,t);
        frame.normal=Unit(Interpolate(Start.normal,End.normal,t),Start.normal);
        const Vec3 side=Interpolate(Start.side,End.side,t);
        const double projection=Dot(side,frame.normal);
        frame.side=Unit(Sub(side,{projection*frame.normal.x,projection*frame.normal.y,projection*frame.normal.z}),Start.side);
        frame.up=Cross(frame.normal,frame.side);
        return frame;
    };
    if(havePrevious&&phase==Phase::Ready&&dt>remaining)
    {
        // Start a fresh transit at the whistle. A cage already inside the
        // opening has no observed entry during play.
        const double ready=remaining,start=ready/dt;
        for(int id=0;id<10;++id)previous[id]=Interpolate(previous[id],positions[id],start);
        for(int i=0;i<2;++i)previousGoals[i]=FrameAt(previousGoals[i],goals[i],start);
        AdvanceClock(ready);dt-=ready;
    }
    const bool mayScore=phase==Phase::Practice||phase==Phase::Playing;
    // A frame spanning the end whistle may only score in its playing portion.
    const double fraction=phase==Phase::Playing?std::min(1.0,remaining/dt):practiceFraction;
    if(havePrevious&&mayScore)
    {
        // Along a straight segment a retreat precedes an outbound goal, but
        // follows an inbound reverse passage. Never erase a new goal's offside.
        const auto ClearRetreat=[&](bool returning)
        {
            for(int team=0;team<2;++team)if(offside[team])
            {
                const int striker=team*5;
                const double dx=positions[striker].x-previous[striker].x;
                const bool headingHome=team==0?dx<0:dx>0;
                if(headingHome==returning&&TeamRetreated(team,positions,fraction))offside[team]=false;
            }
        };
        ClearRetreat(false);
        auto finalGoals=goals;
        if(fraction<1)for(int i=0;i<2;++i)finalGoals[i]=FrameAt(previousGoals[i],goals[i],fraction);
        for(int id=0;id<10;++id)if(active[id]&&previousActive[id])for(int team=0;team<2;++team)
        {
            const int Index=1-team;const auto& End=finalGoals[Index];
            const Vec3 Last=Interpolate(previous[id],positions[id],fraction);
            const bool BodyMoved=std::abs(Dot(Sub(Last,previous[id]),End.normal))>Epsilon;
            ProcessMotion(id,team,Canonical(previous[id],previousGoals[Index],Index),Canonical(Last,End,Index),BodyMoved);
        }
        ClearRetreat(true);
    }
    previous=positions;previousGoals=goals;previousActive=active;havePrevious=true;AdvanceClock(dt);
}
}
