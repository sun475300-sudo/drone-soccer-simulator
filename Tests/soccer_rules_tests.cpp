#include "DroneSoccerRules.h"
#include "AIRecovery.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace drone_soccer;
namespace
{
int checks=0;
void Check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
bool Near(double a,double b){return std::abs(a-b)<1e-7;}
std::array<Vec3,10> Homes()
{
    std::array<Vec3,10> p{};
    for(int i=0;i<10;++i)p[i]={i<5?-6.5:6.5,-2.4+(i%5)*1.2,0.2};
    return p;
}
void At(MatchRules& m,std::array<Vec3,10>& p,int id,double x,double y=0,double z=3,double dt=.01)
{
    p[id]={x,y,z};m.Update(p,dt);
}
void Forward(MatchRules& m,std::array<Vec3,10>& p,int team)
{
    const int id=team*5;const double sign=team==0?1.0:-1.0;
    At(m,p,id,sign*6.1);At(m,p,id,sign*6.9);
}
void TestProfileAndPractice()
{
    Check(Near(RuleProfileFIDA40::Length,16)&&Near(RuleProfileFIDA40::Width,7)&&Near(RuleProfileFIDA40::Height,4.5),"Incorrect recommended FIDA arena");
    Check(Near(RuleProfileFIDA40::GoalX,6.5)&&Near(RuleProfileFIDA40::GoalHeight,3),"Incorrect legal goal position");
    Check(Near(RuleProfileFIDA40::GoalInnerRadius-RuleProfileFIDA40::BallRadius,.1),"Whole-ball aperture clearance missing");
    MatchRules m;auto p=Homes();
    Check(m.GetPhase()==Phase::Practice&&m.CurrentSet()==0&&m.IsArmingAllowed(),"Practice defaults incorrect");
    At(m,p,0,6.1);At(m,p,0,6.9);
    Check(m.Score(0)==1&&m.GetPhase()==Phase::Practice,"Practice scoring should use the same geometry without match clock");
}
void TestFullPassAndBounce()
{
    MatchRules m;auto p=Homes();At(m,p,0,6.1);At(m,p,0,6.5);
    Check(m.Score(0)==0,"Centre-plane crossing counted before entire ball cleared");
    At(m,p,0,6.77);Check(m.Score(0)==0,"Ball touching the rear hoop slab counted too early");
    At(m,p,0,6.79);Check(m.Score(0)==1&&m.IsOffside(0),"Complete forward transit should score and set team offside");
    At(m,p,0,7.2);Check(m.Score(0)==1,"Remaining behind goal scored twice");
    m.Reset();p=Homes();At(m,p,0,6.1);At(m,p,0,6.6);At(m,p,0,6.1);
    Check(m.Score(0)==0,"A ball bouncing back before fully exiting scored");
    m.Reset();p=Homes();At(m,p,0,6.5);At(m,p,0,6.9);
    Check(m.Score(0)==0,"First observation inside a hoop invented an entry");
    m.Reset();p=Homes();At(m,p,5,-6.1);At(m,p,5,-6.9);
    Check(m.Score(1)==1&&m.Score(0)==0,"Mirrored team scoring direction is wrong");
}
void TestRolesAndEdges()
{
    // A cage that rubs along the rim is still inside; one that would have to cut through it is not.
    for(double y:{0.0,.099,.1,.109,.111,.3})
    {
        MatchRules m;auto p=Homes();At(m,p,0,6.1,y);At(m,p,0,6.9,y);
        Check(m.Score(0)==(y<.11?1:0),"Sphere clearance or edge-grazing decision incorrect");
    }
    {
        // Recorded in the released game: the ball bumps the front of the hoop, slides in and leaves at the back.
        MatchRules m;auto p=Homes();
        for(const auto& step:{Vec3{6.1,.40,3},Vec3{6.23,.27,3},Vec3{6.38,.12,3},Vec3{6.43,.09,3},Vec3{6.5,.05,3},Vec3{6.7,.03,3},Vec3{6.9,.2,3}})
            At(m,p,0,step.x,step.y,step.z);
        Check(m.Score(0)==1&&m.IsOffside(0),"A whole ball that slid over the rim into the hoop was not counted");
        m.Reset();p=Homes();
        for(const auto& step:{Vec3{6.1,.40,3},Vec3{6.23,.27,3},Vec3{6.38,.12,3},Vec3{6.1,.3,3}})At(m,p,0,step.x,step.y,step.z);
        Check(m.Score(0)==0&&!m.IsOffside(0),"A ball that bounced off the front of the hoop scored");
        m.Reset();p=Homes();At(m,p,0,6.1,.8);At(m,p,0,6.9,.8);
        Check(m.Score(0)==0&&!m.IsOffside(0),"Flying past beside the hoop scored");
    }
    MatchRules m;auto p=Homes();At(m,p,0,6.1,0,3.12);At(m,p,0,6.9,0,3.12);
    Check(m.Score(0)==0,"Vertical ball surface intersected hoop but still scored");
    m.Reset();p=Homes();At(m,p,1,6.1);At(m,p,1,6.9);
    Check(m.Score(0)==0&&!m.IsOffside(0),"Non-striker scored or created striker offside");
    m.Reset();p=Homes();m.SetActive(0,false);At(m,p,0,6.1);At(m,p,0,6.9);
    Check(m.Score(0)==0,"Inactive striker scored");
}
void TestOffsideAndPenalties()
{
    MatchRules m;auto p=Homes();At(m,p,0,6.9);At(m,p,0,6.1);
    Check(m.Score(0)==0&&m.IsOffside(0),"Reverse opponent-goal passage must set offside without scoring");
    At(m,p,0,6.9);Check(m.Score(0)==0&&m.Penalties(0)==1,"Ignoring offside must not produce a consecutive score");
    p[1].x=.1;At(m,p,0,-.5);
    Check(m.IsOffside(0),"Striker alone returning incorrectly cleared team offside");
    p[1].x=-.1;m.Update(p,.01);
    Check(m.IsOffside(0),"A teammate's body still overlapping centre line cleared offside");
    p[1].x=-.21;m.Update(p,.01);Check(!m.IsOffside(0),"All five complete bodies retreated but offside remained");
    Forward(m,p,0);Check(m.Score(0)==1,"Goal after valid team retreat did not score");
    p[1].x=1;At(m,p,0,-.5);m.SetActive(1,false);m.Update(p,.01);
    Check(!m.IsOffside(0),"A formally inactive withdrawn player blocked active-team retreat");
    m.Reset();p=Homes();At(m,p,2,-6.9);At(m,p,2,-6.7);
    Check(m.Penalties(0)==1,"Partial reverse entry into own goal was not penalized");
    At(m,p,2,-6.65);Check(m.Penalties(0)==1,"A single reverse entry generated repeated penalties");
    At(m,p,2,-6.9);At(m,p,2,-6.7);Check(m.Penalties(0)==2,"A separate reverse entry was not tracked");
    m.Reset();p=Homes();At(m,p,2,-6.1);At(m,p,2,-6.9);
    Check(m.Penalties(0)==0,"Legal own-goal front-to-back transit was penalized");
}
void TestRecordedPracticeAttacks()
{
    // Key samples from two safety3 keyboard flights at 30 game frames/s, positions in metres.
    struct Sample{int frame;Vec3 position;int score;bool offside;int penalties;};
    const auto Replay=[](int team,const auto& flight)
    {
        MatchRules m;auto p=Homes();int previous=flight[0].frame-1;
        for(const auto& sample:flight)
        {
            p[team*5]=sample.position;
            m.Update(p,(sample.frame-previous)/30.);
            previous=sample.frame;
            Check(m.Score(team)==sample.score&&m.Score(1-team)==0,"Recorded attack changed the score on the wrong frame");
            Check(m.IsOffside(team)==sample.offside,"Recorded retreat changed offside on the wrong frame");
            Check(m.Penalties(team)==sample.penalties&&m.Penalties(1-team)==0,"Recorded offside repeat must incur one penalty");
        }
    };
    const Sample blue[]={
        {187,{6.20912,0.00885,3.04387},0,false,0},
        {190,{6.49499,0.00910,3.04199},0,false,0},
        {193,{6.72413,0.00938,3.04143},0,false,0},
        {194,{6.78673,0.00949,3.04133},1,true,0},
        {204,{7.02654,0.01081,3.03771},1,true,0},
        {220,{6.46585,0.01363,3.01608},1,true,0},
        {223,{6.19830,0.01428,3.01217},1,true,0},
        {269,{-0.14200,0.02544,3.00536},1,true,0},
        {270,{-0.26102,0.02566,3.00487},1,false,0},
        {354,{6.10181,0.02849,3.02909},1,false,0},
        {358,{6.54046,0.02852,3.02951},1,false,0},
        {360,{6.73519,0.02857,3.02794},1,false,0},
        {361,{6.82412,0.02860,3.02693},2,true,0},
        {372,{7.34859,0.02955,3.02533},2,true,0},
        {422,{6.47778,0.03889,3.02911},2,true,0},
        {426,{6.13762,0.04008,3.03448},2,true,0},
        {460,{3.68768,0.04962,3.01505},2,true,0},
        {494,{6.20239,0.05130,3.02539},2,true,0},
        {497,{6.47736,0.05136,3.02639},2,true,0},
        {500,{6.74804,0.05142,3.02839},2,true,0},
        {501,{6.83574,0.05145,3.02840},2,true,1},
        {520,{7.65526,0.05343,3.05326},2,true,1},
    };
    // WG-01 enters level, climbing, then descending. The second retreat clears by less than a millimetre.
    const Sample red[]={
        {199,{-5.99418,-0.00349,3.03260},0,false,0},
        {203,{-6.46566,-0.00370,3.02414},0,false,0},
        {206,{-6.75377,-0.00390,3.01961},0,false,0},
        {207,{-6.83531,-0.00397,3.01915},1,true,0},
        {220,{-7.27644,-0.00522,3.02456},1,true,0},
        {252,{-6.51491,-0.00945,2.99013},1,true,0},
        {257,{-5.96035,-0.01034,2.99185},1,true,0},
        {307,{0.19635,-0.01938,2.68398},1,true,0},
        {308,{0.28699,-0.01953,2.68310},1,false,0},
        {368,{-3.93874,-0.02358,2.69411},1,false,0},
        {382,{-5.55201,-0.02425,2.80047},1,false,0},
        {390,{-6.43892,-0.02469,2.96773},1,false,0},
        {393,{-6.73873,-0.02489,3.01098},1,false,0},
        {394,{-6.83027,-0.02497,3.02215},2,true,0},
        {410,{-7.59915,-0.02680,3.04794},2,true,0},
        {443,{-6.44042,-0.03347,2.98342},2,true,0},
        {446,{-6.02613,-0.03442,2.99307},2,true,0},
        {490,{0.08485,-0.04847,3.25825},2,true,0},
        {491,{0.20080,-0.04875,3.25941},2,false,0},
        {546,{-3.15582,-0.05068,3.26979},2,false,0},
        {558,{-4.91016,-0.04958,3.18561},2,false,0},
        {568,{-6.27786,-0.04885,3.01465},2,false,0},
        {570,{-6.50501,-0.04878,2.98903},2,false,0},
        {572,{-6.70401,-0.04876,2.96858},2,false,0},
        {573,{-6.79197,-0.04878,2.96058},3,true,0},
        {584,{-7.23621,-0.04986,2.96059},3,true,0},
    };
    Replay(0,blue);
    Replay(1,red);
}
void TestAngledOwnGoalEntry()
{
    for(int team:{0,1})
    {
        const double sign=team==0?-1.0:1.0;
        const int id=team*5+2;
        for(int frames:{1,8,12,24,48,96})
        {
            MatchRules m;auto p=Homes();
            for(int step=0;step<=frames;++step)
            {
                const double d=.4-.8*step/frames;
                At(m,p,id,sign*(6.5+d),.08+.15*d,3,.4/frames);
            }
            Check(m.Penalties(team)==1,"Angled reverse transit must incur exactly one penalty");
        }
        MatchRules m;auto p=Homes();
        At(m,p,id,sign*6.9,.3);At(m,p,id,sign*6.1,-.3);
        Check(m.Penalties(team)==1,"The ball fit only between samples");
        At(m,p,id,sign*6.9,.3);At(m,p,id,sign*6.1,.1);
        Check(m.Penalties(team)==1,"An outside pass was penalized");
        At(m,p,id,sign*6.9,.3);At(m,p,id,sign*6.67,.15);At(m,p,id,sign*6.9,0);
        Check(m.Penalties(team)==1,"A withdrawal toward the rear was counted as reverse entry");
    }
}
void TestClockAndSetWins()
{
    MatchRules m;auto p=Homes();m.StartMatch();
    Check(m.GetPhase()==Phase::Ready&&Near(m.Remaining(),10)&&m.CurrentSet()==1&&!m.IsArmingAllowed(),"Ready gate incorrect");
    At(m,p,0,6.1);At(m,p,0,6.9);
    Check(m.Score(0)==0,"Ready phase allowed scoring");
    m.Update(p,m.Remaining());Check(m.GetPhase()==Phase::Playing&&Near(m.Remaining(),180)&&m.IsArmingAllowed(),"Playing did not start after ten seconds");
    At(m,p,0,6.1);At(m,p,0,6.9); // reverse then forward: reset offside by full team retreat first.
    m.StartMatch();p=Homes();m.Update(p,10);Forward(m,p,0);m.Update(p,m.Remaining());
    Check(m.SetWins(0)==1&&m.CurrentSet()==1&&m.GetPhase()==Phase::Break&&Near(m.Remaining(),300),"First set winner or maintenance interval incorrect");
    Check(!m.IsArmingAllowed(),"Maintenance break allowed arming");
    const int scored=m.Score(0);Forward(m,p,1);Check(m.Score(0)==scored&&m.Score(1)==0,"Break phase allowed goals");
    m.Update(p,m.Remaining());Check(m.CurrentSet()==2&&m.GetPhase()==Phase::Ready&&m.Score(0)==0,"New set did not clear set score");
    m.Update(p,10);p=Homes();m.Update(p,.01);Forward(m,p,0);m.Update(p,m.Remaining());
    Check(m.GetPhase()==Phase::Finished&&m.SetWins(0)==2&&m.CurrentSet()==2&&!m.IsArmingAllowed(),"Best-of-three match did not finish after two set wins");
    Forward(m,p,1);Check(m.Score(1)==0,"Finished match still scored goals");
    m.StartPractice();Check(m.GetPhase()==Phase::Practice&&m.SetWins(0)==0&&m.Penalties(0)==0,"Practice reset retained match sanctions or wins");
}
void TestDrawsCarryAndWhistle()
{
    MatchRules m;auto p=Homes();m.StartMatch();m.Update(p,300);
    Check(m.GetPhase()==Phase::Break&&Near(m.Remaining(),190)&&m.CurrentSet()==1,"Large dt lost state-transition carry");
    m.StartMatch();m.Update(p,1e12);
    Check(m.GetPhase()==Phase::Finished&&m.CurrentSet()==3&&m.SetWins(0)==0&&m.SetWins(1)==0,"Three draws should finish as a draw without an invented winner");
    m.StartMatch();p=Homes();m.Update(p,10);Forward(m,p,0);m.Update(p,m.Remaining());
    m.Update(p,300+10+180+300+10+180);
    Check(m.GetPhase()==Phase::Finished&&m.SetWins(0)==1&&m.SetWins(1)==0,"One set win plus two draws should preserve the winning set total");
    m.StartMatch();p=Homes();m.Update(p,10);At(m,p,0,6.1,0,3,179.9);At(m,p,0,6.9,0,3,1.0);
    Check(m.Score(0)==0&&m.GetPhase()==Phase::Break,"A full crossing after the end whistle was counted");
    m.StartMatch();p=Homes();m.Update(p,10);At(m,p,0,6.1,0,3,179.1);At(m,p,0,6.9,0,3,1.0);
    Check(m.Score(0)==1&&m.SetWins(0)==1,"A full crossing before the end whistle was discarded");
}
void TestStartWhistle()
{
    for(int team:{0,1})
    {
        const int striker=team*5;
        const double sign=team==0?1.0:-1.0;
        for(double ready:{.005,.025})for(int steps:{1,2,10,20})
        {
            // The cage enters at 15 ms and leaves at 85 ms. Only a passage
            // starting after the whistle counts, even across multiple frames.
            MatchRules m;auto p=Homes();m.StartMatch();
            At(m,p,striker,sign*6.1,0,3,10-ready);
            Check(!m.IsArmingAllowed()&&m.GetPhase()==Phase::Ready,"Start clipping unlocked motors early");
            for(int step=1;step<=steps;++step)At(m,p,striker,sign*(6.1+.8*step/steps),0,3,.1/steps);
            const bool legal=ready<.015;
            Check(m.Score(team)==(legal?1:0)&&m.IsOffside(team)==legal,"Start whistle changed the ruling with frame rate");
            Check(m.IsArmingAllowed()&&m.GetPhase()==Phase::Playing&&Near(m.Remaining(),180-.1+ready),"Start clipping changed playing time");
        }
        for(double atWhistle:{6.19,6.21})
        {
            // At the whistle the moving ring is centred at 6.48 m, so the
            // approaching cage first touches it at 6.20 m.
            MatchRules m;auto p=Homes();auto goals=NominalGoalFrames();m.StartMatch();
            goals[1-team].center.x=sign*6.46;p[striker]={sign*(2*atWhistle-6.9),0,3};
            m.Update(p,9.6,goals);
            goals[1-team].center.x=sign*6.5;p[striker].x=sign*6.9;
            m.Update(p,.8,goals);
            Check(m.Score(team)==(atWhistle<6.20?1:0),"Aircraft and moving goal used different start times");
        }
    }
}
void TestWhistleBoundaries()
{
    for(int team:{0,1})for(double offset:{-1e-6,0.,1e-6})
    {
        const int id=team*5;
        const double sign=team==0?1.0:-1.0;
        // Flying at 8 m/s, the cage touches the front face after 15 ms.
        // Touching at the start signal is legal. Already entering is not.
        MatchRules m;auto p=Homes();m.StartMatch();
        At(m,p,id,sign*6.1,0,3,10-.015-offset);
        At(m,p,id,sign*6.9,0,3,.1);
        Check(m.Score(team)==(offset<=0?1:0),"First contact at the start whistle must allow a full passage");

        // Advance the full clock to exercise cumulative roundoff, then
        // finish the passage just before, at, or after the end signal.
        m.StartMatch();p=Homes();m.Update(p,10);
        constexpr int fps=60;
        for(int left=180*fps-1;left>=0;--left)
        {
            const double seconds=left>6?.1:double(left)/fps;
            At(m,p,id,sign*(6.78-8*(seconds+offset)),0,3,1.0/fps);
        }
        const int score=offset<=0?1:0;
        Check(m.GetPhase()==Phase::Break&&m.Score(team)==score&&m.SetWins(team)==score,
            "A complete passage at the final whistle must count toward the set result");
    }
}
void TestInvalidInputsAndReset()
{
    MatchRules m;auto p=Homes();m.StartMatch();m.Update(p,-1);m.Update(p,0);m.Update(p,std::numeric_limits<double>::infinity());m.Update(p,std::numeric_limits<double>::quiet_NaN());
    Check(Near(m.Remaining(),10),"Invalid dt changed clock");
    p[0].x=std::numeric_limits<double>::quiet_NaN();m.Update(p,3);Check(Near(m.Remaining(),10),"Invalid pose changed clock");
    for(const bool partial:{false,true})
    {
        m.StartMatch();p=Homes();m.Update(p,10);At(m,p,0,6.1);
        if(partial)At(m,p,0,6.5);
        const double remaining=m.Remaining();
        At(m,p,0,6.5,std::numeric_limits<double>::quiet_NaN());
        Check(Near(m.Remaining(),remaining),"Invalid pose consumed playing time");
        if(partial)At(m,p,0,6.6);
        At(m,p,0,6.9);
        Check(m.Score(0)==0&&!m.IsOffside(0),"Missing pose bridged a goal transit");
        At(m,p,0,6.9,1);At(m,p,0,6.1,1);Forward(m,p,0);
        Check(m.Score(0)==1&&m.IsOffside(0),"A valid goal after tracking recovery was lost");
    }
    m.SetActive(-1,false);m.SetActive(10,false);Check(m.Score(-1)==0&&m.Penalties(3)==0&&!m.IsOffside(5)&&m.SetWins(-1)==0,"Invalid IDs caused an invalid result");
    m.Reset();p=Homes();Forward(m,p,0);Check(m.Score(0)==1,"Reset did not restore all active players");
    m.Reset();Check(m.Score(0)==0&&!m.IsOffside(0)&&m.Penalties(0)==0&&m.CurrentSet()==0,"Reset did not clear rule state");
}
void TestMovingGoalFrames()
{
    auto p=Homes();auto g=NominalGoalFrames();MatchRules m;
    g[1].center.y=.14;p[0]={6.1,.14,3};m.Update(p,.01,g);p[0].x=6.9;m.Update(p,.01,g);
    Check(m.Score(0)==1,"Translated hoop did not score its actual aperture");
    m.Reset();p=Homes();p[0]={6.1,0,3};m.Update(p,.01,g);p[0].x=6.9;m.Update(p,.01,g);
    Check(m.Score(0)==0,"Fixed nominal aperture scored outside the moved hoop");
    const double c=std::cos(.17),s=std::sin(.17);
    g=NominalGoalFrames();g[1].normal={c,s,0};g[1].side={-s,c,0};
    m.Reset();p=Homes();p[0]={6.5-.4*c,-.4*s,3};m.Update(p,.01,g);p[0]={6.5+.4*c,.4*s,3};m.Update(p,.01,g);
    Check(m.Score(0)==1,"Rotated hoop forward transit was not transformed into its local frame");
    g=NominalGoalFrames();g[1].normal={c,0,-s};g[1].up={s,0,c};
    m.Reset();p=Homes();p[0]={6.5-.4*c,0,3+.4*s};m.Update(p,.01,g);p[0]={6.5+.4*c,0,3-.4*s};m.Update(p,.01,g);
    Check(m.Score(0)==1,"Tilted hoop height and normal were not applied together");
    g=NominalGoalFrames();m.Reset();p=Homes();p[0]={6.5,0,3};g[1].center.x=6.9;m.Update(p,.01,g);g[1].center.x=6.1;m.Update(p,.01,g);
    Check(m.Score(0)==0,"A moving hoop swept over a stationary aircraft and created a goal");
    m.Reset();g=NominalGoalFrames();p=Homes();p[0]={6.1,0,3};m.Update(p,.01,g);g[1].normal={0,0,0};m.Update(p,.01,g);g=NominalGoalFrames();p[0].x=6.9;m.Update(p,.01,g);
    Check(m.Score(0)==0,"Invalid goal pose followed by recovery invented a transit");
}

void TestBothTeamsAllRoles()
{
    for(int team=0;team<2;++team)for(int role=0;role<5;++role)
    {
        MatchRules m;auto p=Homes();const int id=team*5+role;const double direction=team==0?1.0:-1.0;
        At(m,p,id,direction*6.1);At(m,p,id,direction*6.9);
        Check(m.Score(team)==(role==0?1:0),"One of the ten role/team combinations had incorrect scoring eligibility");
        Check(m.Score(1-team)==0,"A goal changed the opposing team's score");
        Check(m.IsOffside(team)==(role==0),"One of the ten role/team combinations had incorrect offside eligibility");
    }
}

void TestTransitIntegrity()
{
    MatchRules m;auto p=Homes();
    At(m,p,0,6.1,.08);At(m,p,0,6.9,-.08);
    Check(m.Score(0)==1,"Diagonal flight entirely inside the conservative aperture clearance did not score");
    m.Reset();p=Homes();At(m,p,0,6.1);At(m,p,0,6.5,.11);At(m,p,0,6.9);
    Check(m.Score(0)==0&&!m.IsOffside(0),"A transit leaving the opening halfway through became a goal");
    m.Reset();p=Homes();At(m,p,0,6.1);At(m,p,0,6.6);At(m,p,0,6.1);At(m,p,0,6.9);
    Check(m.Score(0)==1,"A cancelled bounce poisoned the next complete legal transit");
    for(int sample=0;sample<100;++sample)At(m,p,0,6.9+sample*.001);
    Check(m.Score(0)==1&&m.Penalties(0)==0,"Repeated samples behind the goal generated duplicate decisions");
    m.Reset();p=Homes();At(m,p,5,-6.9);
    Check(m.Score(1)==0&&!m.IsOffside(1),"Initial observation behind the red attack goal invented a passage");
    At(m,p,5,-6.1);At(m,p,5,-6.9);
    Check(m.Score(1)==0&&m.IsOffside(1)&&m.Penalties(1)==1,"Red repeated attack while offside did not mirror blue sanctions");
}

void TestReactivatedPlayers()
{
    for(int team:{0,1})
    {
        MatchRules m;auto p=Homes();
        const int id=team*5,opponent=(1-team)*5;
        const double sign=team==0?1.0:-1.0;
        m.SetActive(id,false);p[id]={sign*6.1,0,3};
        At(m,p,opponent,-sign*6.1);At(m,p,opponent,-sign*6.5);
        m.SetActive(id,true);m.SetActive(opponent,true);
        p[id].x=sign*6.9;At(m,p,opponent,-sign*6.9);
        Check(m.Score(team)==0&&!m.IsOffside(team),"Reactivation joined an inactive position to a goal");
        Check(m.Score(1-team)==1&&m.IsOffside(1-team),"Roster change interrupted another striker's valid transit");

        m.Reset();p=Homes();At(m,p,id,sign*6.9);
        m.SetActive(id,false);m.SetActive(id,true);At(m,p,id,sign*6.1);
        Check(!m.IsOffside(team),"A roster gap between samples invented a reverse passage");
        At(m,p,id,sign*6.9);
        Check(m.Score(team)==1&&m.Penalties(team)==0,"First fully observed goal after reactivation was lost");

        m.Reset();p=Homes();m.SetActive(id,false);At(m,p,id,-sign*6.9);
        m.SetActive(id,true);At(m,p,id,-sign*6.7);At(m,p,id,-sign*6.1);
        Check(m.Penalties(team)==0,"Reactivation inside the own hoop invented a penalty");
        At(m,p,id,-sign*6.9);At(m,p,id,-sign*6.7);
        Check(m.Penalties(team)==1,"A later observed reverse entry was not penalized exactly once");
    }
}

void TestIndividualReset()
{
    for(int team:{0,1})
    {
        MatchRules m;auto p=Homes();
        const int id=team*5,opponent=(1-team)*5;
        const double home=team==0?-1.0:1.0;
        m.StartMatch();m.Update(p,10);
        // Backspace from behind the own ring must not sweep the cage through it.
        p[id]={home*6.81,0,3.30};
        At(m,p,opponent,home*6.1);At(m,p,opponent,home*6.42);
        m.ResetMotion(id);
        p[id]={home*6.5,0,.25};At(m,p,opponent,home*6.9);
        Check(m.Penalties(team)==0,"A reset to the starting pad created a reverse-entry penalty");
        Check(m.Score(1-team)==1&&m.IsOffside(1-team),"Individual reset interrupted another aircraft's goal");
        Check(m.GetPhase()==Phase::Playing&&Near(m.Remaining(),179.97),"Individual reset changed the match clock");
        At(m,p,id,home*6.81);At(m,p,id,home*6.7);
        Check(m.Penalties(team)==1,"Real reverse entry after a reset was missed");
        m.ResetMotion(id);
        Check(m.Penalties(team)==1&&m.Score(1-team)==1&&m.IsOffside(1-team),"Individual reset erased a prior decision");

        m.Reset();p=Homes();At(m,p,id,-home*6.1);At(m,p,id,-home*6.5);
        m.ResetMotion(id);At(m,p,id,-home*6.6);At(m,p,id,-home*6.9);
        Check(m.Score(team)==0&&!m.IsOffside(team),"Partial transit survived a position reset");
        m.SetActive(id,false);m.ResetMotion(id);Forward(m,p,team);
        Check(m.Score(team)==0&&!m.IsOffside(team),"Reset reactivated an excluded practice striker");
        m.Reset();p=Homes();Forward(m,p,team);
        Check(m.Score(team)==1&&m.Penalties(team)==0,"Full reset failed to restore normal scoring");
    }
}

void TestBothTeamRetreatBoundaries()
{
    for(int team=0;team<2;++team)
    {
        MatchRules m;auto p=Homes();
        const int striker=team*5,teammate=striker+1;
        const double ownSide=team==0?-1.0:1.0;
        // Hold the teammate on the line for the entire return segment.
        p[teammate].x=ownSide*RuleProfileFIDA40::BallRadius;
        Forward(m,p,team);
        At(m,p,striker,ownSide*.5);
        Check(m.IsOffside(team),"A team cleared offside while a teammate's body still touched the centre line");
        p[teammate].x=ownSide*(RuleProfileFIDA40::BallRadius+1e-10);m.Update(p,.01);
        Check(m.IsOffside(team),"Numerical noise at the centre line incorrectly cleared offside");
        p[teammate].x=ownSide*(RuleProfileFIDA40::BallRadius+.000001);m.Update(p,.01);
        Check(!m.IsOffside(team),"A complete mirrored team retreat failed to clear offside");
        Forward(m,p,team);
        Check(m.Score(team)==2&&m.Score(1-team)==0,"The next goal after a valid mirrored retreat did not increment only that team");
    }
}
void TestRetreatBetweenSamples()
{
    for(int team:{0,1})
    {
        const int striker=team*5,teammate=striker+1;
        const double home=team==0?-1.0:1.0;
        for(int steps:{1,2,10})for(bool overlap:{false,true})
        {
            MatchRules m;auto p=Homes();Forward(m,p,team);
            // Two aircraft a metre apart fly at 2 m/s. A 23 cm start gives
            // 10 ms with both fully home. A 21 cm start only permits contact.
            const double start=overlap?.23:.21;
            p[teammate]={home*start,1,3};At(m,p,striker,home*.19);
            for(int step=1;step<=steps;++step)
            {
                const double travel=.04*step/steps;
                p[striker].x=home*(.19+travel);p[teammate].x=home*(start-travel);
                m.Update(p,.02/steps);
            }
            Check(m.IsOffside(team)!=overlap,"Retreat must require simultaneous full clearance between samples");
            Forward(m,p,team);
            Check(m.Score(team)==(overlap?2:1)&&m.Penalties(team)==(overlap?0:1),"Sampling changed the ruling on the next attack");
            Check(m.IsOffside(team),"A previous retreat cancelled the next goal's offside");
        }
        for(double left:{.002,.010})
        {
            MatchRules m;auto p=Homes();m.StartMatch();m.Update(p,10);Forward(m,p,team);
            p[teammate]={home*.23,1,3};At(m,p,striker,home*.19,0,3,m.Remaining()-left);
            p[teammate].x=home*.19;At(m,p,striker,home*.23,0,3,.02);
            Check(m.GetPhase()==Phase::Break&&m.IsOffside(team)==(left<.005),"Retreat crossed the end whistle");
        }
        MatchRules m;auto p=Homes();Forward(m,p,team);
        p[teammate]={home*.23,1,3};At(m,p,striker,home*.19);
        m.SetActive(teammate,false);m.SetActive(teammate,true);
        p[teammate].x=home*.19;At(m,p,striker,home*.23);
        Check(m.IsOffside(team),"Interpolating across a roster gap invented a team retreat");
        p[teammate].x=home*.23;m.Update(p,.02);
        Check(!m.IsOffside(team),"Fully observed retreat after reactivation was lost");

        m.Reset();p=Homes();At(m,p,striker,home*.5);At(m,p,striker,-home*6.9);
        Check(m.Score(team)==1&&m.IsOffside(team),"Retreat before the goal erased the new offside");
        At(m,p,striker,home*.5);
        Check(!m.IsOffside(team),"Return after a reverse transit in one sample did not clear offside");

        m.Reset();p=Homes();Forward(m,p,team);
        p[teammate]={home*.19,1,3};At(m,p,striker,home*1.0);
        p[teammate].x=home*.5;At(m,p,striker,-home*6.9,0,3,2.0);
        Check(m.Score(team)==2&&m.Penalties(team)==0&&m.IsOffside(team),"Retreat and next attack were applied out of order");
    }
}
void TestTimedPracticeFinish()
{
    // The last 125 ms straddle the limit at 75% of the frame. The cage travels
    // at 8 m/s relative to the ring, including when the ring moves outwards.
    for(int team:{0,1})for(double shift:{0.,.04})for(double offset:{-1e-6,0.,1e-6})
    for(int steps:{1,2,4,8,16,32})
    {
        MatchRules m;auto p=Homes();auto goals=NominalGoalFrames();
        const int id=team*5,ring=1-team;
        const double sign=team==0?1.:-1.;
        p[id]={sign*(6.03-8*offset),0,3};
        double elapsed=m.UpdateTimedPractice(p,.03125,goals,179.875);
        for(int i=1;i<=steps;++i)
        {
            const double t=static_cast<double>(i)/steps;
            p[id].x=sign*(6.03-8*offset+(1.+shift)*t);
            goals[ring].center.x=sign*(6.5+shift*t);
            elapsed=m.UpdateTimedPractice(p,.125/steps,goals,elapsed);
        }
        Check(elapsed==RuleProfileFIDA40::SetSeconds,"AI timer included time after the limit");
        Check(m.Score(team)==(offset<=0?1:0)&&m.IsOffside(team)==(offset<=0),"AI result missed the whistle boundary");
        p[id].x=sign*7.3;
        m.UpdateTimedPractice(p,.25,goals,elapsed);
        Check(m.Score(team)==(offset<=0?1:0)&&m.Penalties(team)==0,"Landing changed the timed result");
    }
    MatchRules match;match.StartMatch();
    match.UpdateTimedPractice(Homes(),.125,NominalGoalFrames(),0.);
    Check(match.Remaining()==RuleProfileFIDA40::ReadySeconds,"AI timer advanced an official match");
}
void TestTimedPracticeRecovery()
{
    // The defender is 25 ms short of a grounded failure. The striker clears
    // the hoop in 10 ms. Sampling beyond the whistle must not change either ruling.
    for(float left:{.015625f,.046875f})for(float dt:{left,.0625f})
    {
        ImperialAI::Recovery recovery;
        const auto inverted=[&](float seconds){return recovery.Step(seconds,{5,0,.2},{5,0,2},-1,true,true,1);};
        for(int i=0;i<12;++i)Check(inverted(.03125f)==ImperialAI::RecoveryAction::Track,"Premature grounded failure");
        MatchRules m;auto p=Homes();const auto goals=NominalGoalFrames();
        At(m,p,0,6.1);At(m,p,0,6.7);
        const double start=RuleProfileFIDA40::SetSeconds-left;
        p[0].x+=8.*dt;
        const double elapsed=m.UpdateTimedPractice(p,dt,goals,start);
        Check(elapsed==RuleProfileFIDA40::SetSeconds&&m.Score(0)==1,"Whistle lost the final legal goal");
        const auto action=inverted(static_cast<float>(elapsed-start));
        Check(action==(left<.025?ImperialAI::RecoveryAction::Track:ImperialAI::RecoveryAction::Grounded),
              "AI recovery time crossed the scoring deadline");
    }
}
void TestAIDuelRoles()
{
    for(int count:{3,4})
    {
        MatchRules m;auto p=Homes();for(int id=0;id<10;++id)m.SetActive(id,id==0||(id>=5&&id<5+count));
        Forward(m,p,0);Forward(m,p,1);Check(m.Score(0)==1&&m.Score(1)==1,"Both duel strikers must be eligible");
        for(int id=6;id<5+count;++id){At(m,p,id,-6.1);At(m,p,id,-6.9);Check(m.Score(1)==1,"Duel defender scored");}
        At(m,p,5,.5);Check(m.IsOffside(1),"AI teammates still across half must block next attack");
        for(int id=6;id<5+count;++id)p[id].x=.5;
        m.Update(p,.01);Check(!m.IsOffside(1),"Active AI team retreat must clear offside");
        Forward(m,p,1);Check(m.Score(1)==2,"Duel return did not permit second real rule goal");
        p[1].x=3;At(m,p,0,-.5);Check(!m.IsOffside(0),"Inactive blue roster must not block solo retreat");
    }
}

void TestAIPracticeRoles()
{
    for(int count:{3,4})
    {
        MatchRules m;auto p=Homes();for(int id=0;id<10;++id)m.SetActive(id,id==0||(id>=6&&id<6+count));
        Forward(m,p,0);Check(m.Score(0)==1&&m.IsOffside(0),"AI practice striker failed to score");
        Forward(m,p,1);Check(m.Score(1)==0,"Inactive AI striker scored");
        for(int id=6;id<6+count;++id){At(m,p,id,-6.1);At(m,p,id,-6.9);Check(m.Score(1)==0,"Defender scored without striker role");}
        p[1].x=3;At(m,p,0,-.5);Check(!m.IsOffside(0),"Inactive blue player blocked practice retreat");
        Forward(m,p,0);Check(m.Score(0)==2,"Second legal practice goal missing");
        m.Reset();p=Homes();Forward(m,p,1);Check(m.Score(1)==1,"Reset did not restore red striker");
    }
}
}
int main()
{
    try
    {
        TestProfileAndPractice();TestFullPassAndBounce();TestRolesAndEdges();TestOffsideAndPenalties();TestRecordedPracticeAttacks();TestAngledOwnGoalEntry();
        TestClockAndSetWins();TestDrawsCarryAndWhistle();TestStartWhistle();TestWhistleBoundaries();TestInvalidInputsAndReset();TestMovingGoalFrames();
        TestBothTeamsAllRoles();TestTransitIntegrity();TestReactivatedPlayers();TestIndividualReset();TestBothTeamRetreatBoundaries();TestRetreatBetweenSamples();TestAIPracticeRoles();TestAIDuelRoles();TestTimedPracticeFinish();TestTimedPracticeRecovery();
        std::cout<<"PASS: "<<checks<<" FIDA rule checks (whole-ball goals, roles, offside, penalties, clock, sets and invalid inputs).\n";
        return 0;
    }
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<"\n";return 1;}
}
