#include "ProbeGameMode.h"

#include "Engine/World.h"
#include "Modules/ModuleManager.h"
#include "ProbeBattle.h"

IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, CallsignProbe, "CallsignProbe");

AProbeGameMode::AProbeGameMode()
{
	DefaultPawnClass = nullptr;
	HUDClass = nullptr;
}

void AProbeGameMode::StartPlay()
{
	GetWorld()->SpawnActor<AProbeBattle>();
	Super::StartPlay();
}
