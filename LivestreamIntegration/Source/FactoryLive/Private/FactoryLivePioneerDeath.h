#pragma once

#include "CoreMinimal.h"
#include "FGHealthComponent.h"
#include "FactoryLivePioneerDeath.generated.h"

UCLASS()
class UFactoryLivePioneerDeath final : public UObject
{
    GENERATED_BODY()

public:
    DECLARE_DELEGATE_OneParam(FOnPioneerDeath, AActor*);
    FOnPioneerDeath PauseEffects;

    void Watch(UFGHealthComponent* Next)
    {
        if (Health.Get() == Next) return;
        if (auto* Old = Health.Get()) Old->DeathDelegate.RemoveDynamic(this, &UFactoryLivePioneerDeath::OnDeath);
        Health = Next;
        if (Next) Next->DeathDelegate.AddUniqueDynamic(this, &UFactoryLivePioneerDeath::OnDeath);
    }

    UFUNCTION()
    void OnDeath(AActor* DeadActor)
    {
        if (Health.IsValid() && Health->GetOwner() == DeadActor) PauseEffects.ExecuteIfBound(DeadActor);
    }

private:
    TWeakObjectPtr<UFGHealthComponent> Health;
};
