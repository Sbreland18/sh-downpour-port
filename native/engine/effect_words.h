// The variables of effects made of particles, as the tests' own packages have them. Written with the words of test_words.h; the structures Told (what
// scripts tell an effect), Follower (what goes along with an actor) and Setting (one level of detail) must be there already.
#pragma once

namespace TestPackage
{
    inline constexpr const char* kEffectVariables = // Engine.ParticleSystemComponent
        "one: Template LightEnvironmentClass flag: bAutoActivate bResetOnDetach bUpdateOnDedicatedServer bWasCompleted bSuppressSpawning bWasDeactivated bUpdateComponentInTick bIsActive bWarmingUp bIsCachedInPool bOverrideLODMethod bSkipUpdateDynamicDataDuringTick "
        "bForcedInActive bIsViewRelevanceDirty bDeferredBeamUpdate bRecacheViewRelevance bLODUpdatePending bSkipSpawnCountCheck bJustAttached list-Told: InstanceParameters Vector: OldPosition PartSysVelocity real: WarmupTime EmitterDelay AccumTickTime AccumLODDistanceCheckTime SecondsBeforeInactive "
        "TimeSinceLastForceUpdateTransform MaxTimeBeforeForceUpdateTransform CustomTimeDilation whole: LODLevel EditorLODLevel byte: LODMethod ReplayState things: SMComponents SMMaterialInterfaces wholes: SpawnEvents DeathEvents CollisionEvents KismetEvents delegate: __OnSystemFinished__Delegate";
    inline constexpr const char* kSystemVariables = // Engine.ParticleSystem
        "things: Emitters reals: LODDistances list-Setting: LODSettings real: WarmupTime UpdateTime_Delta Delay DelayLow SecondsBeforeInactive byte: LODMethod SystemUpdateMode Box: FixedRelativeBoundingBox "
        "flag: bSkipSpawnCountCheck bUseDelayRange bUseFixedRelativeBoundingBox real: LODDistanceCheckTime flag: bOrientZAxisTowardCamera bHasPhysics";
    inline constexpr const char* kPoolVariables = // Engine.EmitterPool
        "one: PSCTemplate things: PoolComponents ActiveComponents FreeSMComponents FreeMatInstConsts list-Follower: RelativePSCs whole: MaxActiveEffects IdealStaticMeshComponents IdealMaterialInstanceConstants real: SMC_MIC_ReductionTime SMC_MIC_CurrentReductionTime";
    inline constexpr const char* kTitlePoolVariables = "byte: m_SpawnStrategy real: m_TimeToShrink"; // SHGame.SHEmitterPool
}
