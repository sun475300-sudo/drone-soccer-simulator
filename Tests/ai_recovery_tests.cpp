#include "AIRecovery.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace ImperialAI;
int Checks=0;
void Check(bool V){++Checks;if(!V){std::printf("FAIL check %d\n",Checks);std::exit(1);}}
void CheckDeadlines(int Hz,double Dt)
{
    const Point P{5,0,2.5},Far{6,0,2.5};
    Recovery Ground,Missing,Tilt,Blocked;
    int GroundFrame=0,MissingFrame=0,TiltFrame=0,EscapeFrame=0;
    for(int I=1;I<=Hz*8;++I)
    {
        if(!GroundFrame&&Ground.Step(Dt,{5,0,.2},P,-1,true,true,0)==RecoveryAction::Grounded)GroundFrame=I;
        if(!MissingFrame&&Missing.Step(Dt,P,P,1,false,false,0)==RecoveryAction::Unavailable)MissingFrame=I;
        if(!TiltFrame&&Tilt.Step(Dt,P,P,-1,true,true,0)==RecoveryAction::Failed)TiltFrame=I;
        if(!EscapeFrame&&Blocked.Step(Dt,P,Far,1,true,true,0)==RecoveryAction::Escape)EscapeFrame=I;
    }
    Check(GroundFrame==std::ceil(.4*Hz));
    Check(MissingFrame==std::ceil(1.3*Hz));
    Check(TiltFrame==8*Hz&&EscapeFrame==8*Hz);
    Recovery Early=Blocked;
    const Point Target=Early.GetTarget();
    const int EarlyFrame=static_cast<int>(std::ceil(.6*Hz));
    for(int I=1;I<=EarlyFrame;++I)
        Check(Early.Step(Dt,Target,Far,1,true,true,0)==(I<EarlyFrame?RecoveryAction::Escape:RecoveryAction::Track));
    for(int I=1;I<=3*Hz;++I)
        Check(Blocked.Step(Dt,P,Far,1,true,true,0)==(I<3*Hz?RecoveryAction::Escape:RecoveryAction::Track));
}
int main()
{
    for(int Hz:{20,30,50,60,120,144,240})for(double Dt:{1./Hz,double(1.f/static_cast<float>(Hz))})CheckDeadlines(Hz,Dt);
    // Count only the part of a long frame after each grace period.
    {
        Recovery R;const Point P{5,0,2.5};
        for(int I=0;I<3;++I)R.Step(.25,P,P,1,true,true,0);
        R.Step(.234375,P,P,1,true,true,0);
        Check(R.Step(.25,P,P,1,false,false,0)==RecoveryAction::Track);
        Check(R.Step(.0625,P,P,1,false,false,0)==RecoveryAction::Track);
        Check(R.Step(.01,P,P,1,false,false,0)==RecoveryAction::Unavailable);
    }
    {
        Recovery R;const Point P{5,0,2.5};
        for(int I=0;I<23;++I)R.Step(.25,P,P,1,true,true,0);
        R.Step(.21875,P,P,1,true,true,0);
        for(int I=0;I<8;++I)Check(R.Step(.25,P,P,-1,true,true,0)==RecoveryAction::Track);
        Check(R.Step(.03125,P,P,-1,true,true,0)==RecoveryAction::Failed);
    }
    for(int Rate:{20,30,60,120,240})
    {
        const double Dt=1./Rate;Recovery R;
        for(int I=0;I<Rate*30;++I){const Point P{4.8,.2,2.5};Check(R.Step(Dt,P,P,1,true,true,0)==RecoveryAction::Track);}Check(R.GetAttempts()==0);
        R.Reset();Point P{6.5,1.25,1.2};RecoveryAction A=RecoveryAction::Track;
        for(int I=0;I<Rate*25;++I){A=R.Step(Dt,P,{4.8,0,2.5},1,true,true,0);if(A==RecoveryAction::Failed)break;}
        Check(A==RecoveryAction::Failed&&R.GetAttempts()==2);
        R.Reset();for(int I=0;I<Rate*10;++I){A=R.Step(Dt,P,{4.8,0,2.5},1,true,true,0);if(A==RecoveryAction::Escape)break;}
        Check(A==RecoveryAction::Escape);const Point Escape=R.GetTarget();Check(Escape.X>=1.4&&Escape.X<=6.6&&std::abs(Escape.Y)<=2.8&&Escape.Z>=.65&&Escape.Z<=3.7);
        for(int I=0;I<Rate*3;++I)A=R.Step(Dt,Escape,Escape,1,true,true,0);
        Check(A==RecoveryAction::Track&&R.GetAttempts()==1);
        // Progressing bodies far from their targets must not be called stuck.
        R.Reset();for(int I=0;I<Rate*30;++I){P={4.+I*Dt*.3,0,2.5};Check(R.Step(Dt,P,{P.X+2,0,2.5},1,true,true,0)==RecoveryAction::Track);}Check(R.GetAttempts()==0);
        R.Reset();for(int I=0;I<Rate;++I)A=R.Step(Dt,{5,0,.2},{5,0,2},-1,true,true,0);Check(A==RecoveryAction::Grounded);
        R.Reset();for(int I=0;I<Rate*2;++I)A=R.Step(Dt,{5,0,2},{5,0,2},1,false,false,0);Check(A==RecoveryAction::Unavailable&&R.GetAttempts()==0);
        R.Reset();for(int I=0;I<Rate*10;++I)A=R.Step(Dt,{5,0,2},{5,0,2},-.9,true,true,0);Check(A==RecoveryAction::Failed);
        R.Reset();Check(R.Step(Dt,{std::numeric_limits<double>::quiet_NaN(),0,2},{},1,true,true,0)==RecoveryAction::Failed);
        R.Reset();Check(R.Step(-1,{},{},1,true,true,0)==RecoveryAction::Track);Check(R.Step(1,{},{},1,true,true,0)==RecoveryAction::Track);
    }
    // After two attempts, one uninterrupted second near the target restores the escape budget.
    for(int Hz:{20,30,50,60,120,144,240})for(double Dt:{1./Hz,double(1.f/static_cast<float>(Hz))})for(int Extra:{-1,0,1})
    {
        Recovery R;const Point P{5,0,2.5},Far{6,0,2.5};
        for(int I=0;I<25*Hz&&R.GetAttempts()<2;++I)R.Step(Dt,P,Far,1,true,true,0);
        Check(R.GetAttempts()==2&&R.IsEscaping());
        for(int I=0;I<4*Hz&&R.IsEscaping();++I)R.Step(Dt,P,Far,1,true,true,0);
        for(int I=0;I<Hz+Extra;++I)Check(R.Step(Dt,P,P,1,true,true,0)==RecoveryAction::Track);
        RecoveryAction A=RecoveryAction::Track;
        for(int I=0;I<3*Hz&&A==RecoveryAction::Track;++I)A=R.Step(Dt,P,Far,1,true,true,0);
        Check(A==(Extra<0?RecoveryAction::Failed:RecoveryAction::Escape));
        Check(R.GetAttempts()==(Extra<0?2:3));
    }
    std::printf("PASS %d recovery supervisor checks\n",Checks);return 0;
}
