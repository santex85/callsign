#include "ProbeGameMode.h"

#include "Engine/World.h"
#include "Modules/ModuleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProbeBattle.h"
#include "ProbeHud.h"

IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, CallsignProbe, "CallsignProbe");

AProbeGameMode::AProbeGameMode()
{
	DefaultPawnClass = nullptr;
	HUDClass = nullptr;
}

void AProbeGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	if (FParse::Param(FCommandLine::Get(), TEXT("Watch"))) HUDClass = AProbeHud::StaticClass();
}

void AProbeGameMode::StartPlay()
{
	GetWorld()->SpawnActor<AProbeBattle>();
	Super::StartPlay();
}
