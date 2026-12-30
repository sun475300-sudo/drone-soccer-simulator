#include "ImperialMatchManager.h"
#include "ImperialBuildInfo.h"
#include "ImperialUserData.h"
#include "SoccerDronePawn.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace
{
FString SerializeResult(const FImperialAIResult& R)
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("schema"),2);O->SetStringField(TEXT("session_mode"),R.Settings.Duel?TEXT("duel"):TEXT("defence"));O->SetNumberField(TEXT("opponent_goals"),R.OpponentGoals);O->SetStringField(TEXT("session_id"),R.SessionId);
    O->SetStringField(TEXT("started_utc"),R.StartedUtc);O->SetStringField(TEXT("ended_utc"),R.EndedUtc);
    O->SetStringField(TEXT("stop_reason"),R.StopReason);O->SetStringField(TEXT("completion_reason"),R.CompletionReason);
    O->SetStringField(TEXT("source_sha256"),R.SourceHash);O->SetStringField(TEXT("build_version"),R.BuildVersion);O->SetBoolField(TEXT("test_session"),R.bTestSession);
    O->SetNumberField(TEXT("opponents"),R.Settings.Count);O->SetNumberField(TEXT("difficulty"),R.Settings.Difficulty);O->SetNumberField(TEXT("seed"),R.Settings.Seed);
    O->SetNumberField(TEXT("goals"),R.Goals);O->SetNumberField(TEXT("practice_seconds"),R.PracticeSeconds);O->SetNumberField(TEXT("landing_seconds"),R.LandingSeconds);
    if(R.RecoveryAttempts!=INDEX_NONE)O->SetNumberField(TEXT("recovery_attempts"),R.RecoveryAttempts);
    TArray<TSharedPtr<FJsonValue>> Rows;for(const auto& A:R.Aircraft){auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("id"),A.Id);Row->SetNumberField(TEXT("guard_impacts"),A.GuardImpacts);Row->SetNumberField(TEXT("guard_remaining_percent"),A.GuardRemaining);Rows.Add(MakeShared<FJsonValueObject>(Row));}
    O->SetArrayField(TEXT("aircraft"),Rows);FString Json;FJsonSerializer::Serialize(O,TJsonWriterFactory<>::Create(&Json));return Json;
}
}
void AImperialMatchManager::SnapshotAIResult(const FString& Reason)
{
    if(!CurrentAIResult.Exists()||CurrentAIResult.bSnapshot)return;
    CurrentAIResult.bSnapshot=true;CurrentAIResult.StopReason=Reason;CurrentAIResult.PracticeSeconds=AIAge;CurrentAIResult.Goals=Rules.Score(0);CurrentAIResult.OpponentGoals=Rules.Score(1);
    if(CurrentAIResult.Settings.Duel)
    {
        // Keep the final ruling in the flight record, but no further attack requires a retreat.
        bAIScoringClosed=true;
        UpdateGoalSignals();
    }
    CurrentAIResult.RecoveryAttempts=GetAIRecoveryAttempts();
    for(int32 Id=0;Id<Drones.Num();++Id)if(Id==0||(Id>=AISettings.FirstId()&&Id<AISettings.FirstId()+AISettings.Count))
    {const auto* D=GetDrone(Id);CurrentAIResult.Aircraft.Add({Id,D->GetGuardImpactCount(),D->GetGuardIntegrityPercent()});}
}
void AImperialMatchManager::FinishAIResult(const FString& Reason)
{
    if(!CurrentAIResult.Exists())return;
    SnapshotAIResult(Reason);CurrentAIResult.CompletionReason=Reason;CurrentAIResult.LandingSeconds=AILandingAge;
    const auto Now=FDateTime::UtcNow();CurrentAIResult.EndedUtc=Now.ToIso8601();
    CurrentAIResult.FilePath=FPaths::Combine(ImperialUserData::Path(TEXT("TrainingResults/AI")),FString::Printf(TEXT("%019lld-"),Now.GetTicks())+CurrentAIResult.SessionId+TEXT(".json"));
    LastAIResult=CurrentAIResult;CurrentAIResult={};SaveAIResult();
}
bool AImperialMatchManager::SaveAIResult()
{
    if(!LastAIResult.Exists())return false;if(LastAIResult.bSaved)return true;
    const FString Json=SerializeResult(LastAIResult),Path=LastAIResult.FilePath,Temp=Path+TEXT(".tmp");
    bool Saved=false;FString Existing;
    if(FPaths::FileExists(Path))Saved=FFileHelper::LoadFileToString(Existing,*Path)&&Existing==Json;
    else if(IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true)&&FFileHelper::SaveStringToFile(Json,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
#if PLATFORM_WINDOWS
        // Publish a complete new report atomically. Never replace a previous session.
        Saved=::MoveFileExW(*FPaths::ConvertRelativePathToFull(Temp),*FPaths::ConvertRelativePathToFull(Path),MOVEFILE_WRITE_THROUGH)!=0;
#endif
    }
    LastAIResult.bSaved=Saved;
    Log(Saved?TEXT("AI result saved. Open AI PRACTICE > LAST RESULT to review."):TEXT("AI result could not be saved. LAST RESULT keeps it in memory: RETRY SAVE or explicitly DISCARD UNSAVED."));return Saved;
}
void AImperialMatchManager::DiscardUnsavedAIResult()
{
    if(LastAIResult.Exists()&&!LastAIResult.bSaved){LastAIResult={};Log(TEXT("Unsaved result discarded by request. Saved sessions remain unchanged."));}
}
bool AImperialMatchManager::PrepareToExit()
{
    // Leave the player's aircraft untouched while the AI follows its normal
    // landing path. Never drop an in-memory result on a failed save.
    if(IsAIPracticeActive())
    {
        if(!IsAILanding())StopAIPractice();
        Log(TEXT("AI is landing. Land the blue striker manually; exit again after AI has landed and its result is saved."));
        return false;
    }
    if(LastAIResult.Exists()&&!LastAIResult.bSaved)
    {
        Log(TEXT("Exit paused: AI result is unsaved. Land and disarm, then open AI PRACTICE > LAST RESULT to retry saving or discard it."));
        return false;
    }
    ResetMatch();return true;
}
void AImperialMatchManager::LoadAIResult()
{
    const FString Dir=ImperialUserData::Path(TEXT("TrainingResults/AI"));TArray<FString> Files;
    IFileManager::Get().FindFiles(Files,*FPaths::Combine(Dir,TEXT("*.json")),true,false);Files.Sort([](const FString& A,const FString& B){return A>B;});
    // Startup and the comparison screen must agree on which reports are readable.
    for(int32 I=0;I<FMath::Min(Files.Num(),ImperialAIComparison::MaxListedReports);++I)
    {
        FImperialAIComparisonRecord Record;
        if(ImperialAIComparison::Load(FPaths::Combine(Dir,Files[I]),Record))
        {
            LastAIResult=MoveTemp(Record.Result);
            return;
        }
    }
}
