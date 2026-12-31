// What the kinds of shaders and of shapes want to be told, in the order in which the game's files list it. Read out of the original's own reading of each kind
// (the function at 32 in its table; registered by the 477 calls of 823A5710, the shapes by those of 8276CC38), and each name from the constructor that looks it up.

#include "shader_files.h"

namespace Native
{
    namespace
    {
        // {S} what a shader needs to read the picture made so far
        constexpr std::string_view kScene = "SceneColorTexture SceneDepthTexture MinZ_MaxZRatio ScreenPositionScaleBias PartialPostProcessMask UNUSED";
        // {V} a material's part in a shader for corners
        constexpr std::string_view kCorners =
            "CameraWorldPos ObjectWorldPositionAndRadius ObjectOrientation WindDirectionAndSpeed FoliageImpulseDirection FoliageNormalizedRotationAxisAndAngle "
            "LocalToWorldMatrix GlobalShaderParameter_1 GlobalShaderParameter_2 GlobalShaderParameter_3 MATERIAL";
        // {P} a material's part in a shader for pixels
        constexpr std::string_view kPixels =
            "{V} LocalToWorldMatrix WorldToLocalMatrix WorldToViewMatrix InvViewProjectionMatrix ViewProjectionMatrix GlobalShaderParameter_1 GlobalShaderParameter_2 "
            "GlobalShaderParameter_3 BackBufferResolution DeviceAspectRatio FP720Enabled {S} TwoSidedSign MatInverseGamma DecalFarPlaneDistance "
            "ObjectPostProjectionPosition ObjectMacroUVScales ObjectNDCPosition OcclusionPercentage bEnableScreenDoorFade ScreenDoorFadeSettings ScreenDoorFadeSettings2 "
            "ScreenDoorNoiseTexture";
        // {F} fog that is worked out for corners
        constexpr std::string_view kFog =
            "bUseExponentialHeightFog FogDistanceScale FogExtinctionDistance FogMinHeight FogMaxHeight FogInScattering FogStartDistance ExponentialFogParameters "
            "ExponentialFogColor LightInscatteringColor ExponentialFogLightVector";
        // {D} the shadow of the light that a shader is for
        constexpr std::string_view kShadow = "bReceiveDynamicShadows ScreenToShadowMatrix ShadowBufferAndTexelSize ShadowDepthTexture";
        // {L} a light of any type that throws shadows, in the pass that draws a surface's own color
        constexpr std::string_view kAnyLight =
            "bDynamicDirectionalLight bDynamicSpotLight LightColorAndFalloffExponent SpotDirection SpotAngles bEnableDistanceShadowFading DistanceFadeParameters "
            "LightChannelMask LightAttenuationTexture {D}";

        struct Row
        {
            std::string_view kinds, names;
        };

        // Without the end of a kind's name that only tells variants apart: "<4>", "TRUEFALSE", "0110".
        constexpr Row kRows[] = {
            { "LowQualityShaderName MediumQualityShaderName HighQualityShaderName HwPCFLowQualityShaderName HwPCFMediumQualityShaderName HwPCFHighQualityShaderName "
              "Fetch4PCFLowQualityShaderName Fetch4PCFMediumQualityShaderName Fetch4PCFHighQualityShaderName",
              "{S} ScreenToShadowMatrix InvRandomAngleTextureSize ShadowDepthTexture RandomAngleTexture RefiningSampleOffsets EdgeSampleOffsets ShadowBufferSize "
              "ShadowFadeFraction" },
            { "FDepthDependentHaloApplyPixelShader",
              "{S} InverseSceneTextureSize HaloDepthConstants BackgroundColor" },
            { "FFramePackedStereo3DVertexShader FFXAA3VertexShader FNULLPixelShader FOneColorVertexShader FSplashVertexShader FRestoreColorAndDepthVertexShader "
              "FGammaCorrectionVertexShader FLDRExtractVertexShader FOurUberPostProcessVertexShader FLUTBlenderVertexShader FScreenVertexShader "
              "FEdgePreservingFilterVertexShader THiSampleBlurFilterVertexShader FLightFunctionVertexShader FOcclusionQueryVertexShader FShadowProjectionVertexShader "
              "FModShadowProjectionVertexShader FFluidVertexShader",
              "" },
            { "FFramePackedStereo3DPixelShader",
              "SceneColorTexture InverseGamma ColorScale OverlayColor BBRes MaxStereoscopy SceneDepthTexture ScreenSize" },
            { "FFramePackedPureCopyPixelShader",
              "SceneColorTexture InverseGamma ColorScale OverlayColor BBRes" },
            { "FDistortionApplyScreenVertexShader FSimpleElementVertexShader",
              "Transform" },
            { "FDistortionApplyScreenPixelShader",
              "AccumulatedDistortionTexture SceneColorTexture SceneColorRect StereoTextureModVCoord" },
            { "TDistortionMeshVertexShader TDepthOnlyVertexShader TFogIntegralVertexShader FFogVolumeApplyVertexShader FHitProxyVertexShader "
              "FTextureDensityVertexShader TPPPMeshVertexShader",
              "SHAPE {V}" },
            { "TDistortionMeshPixelShader TDepthOnlySolidPixelShader TDepthOnlyScreenDoorPixelShader FTranslucencyPostRenderDepthPixelShader TPPPMeshPixelShader",
              "{P}" },
            { "TDOFAndBloomGatherPixelShader TDOFGatherPixelShader TBloomGatherPixelShader",
              "PackedParameters MinMaxBlurClamp {S} BloomScaleAndThreshold SceneMultiplier SmallSceneColorTexture" },
            { "TDOFAndBloomGatherVertexShader TFilterVertexShader",
              "SampleOffsets" },
            { "FDOFAndBloomBlendPixelShader",
              "PackedParameters MinMaxBlurClamp {S} BlurredImage BlurredImageSeperateBloom DoFBlurBuffer BloomTintAndScreenBlendThreshold" },
            { "FDOFAndBloomBlendVertexShader",
              "SceneCoordinateScaleBias" },
            { "FRescalePixelShader",
              "tex" },
            { "FFXAA3PixelShader",
              "tex BBRes" },
            { "FOneColorPixelShader",
              "DrawColor" },
            { "FSplashPixelShader",
              "SplashTexture" },
            { "FRestoreDepthOnlyPixelShader FRestoreDownsamplingDepthOnlyPixelShader",
              "DepthTex" },
            { "FRestoreColorAndDepthPixelShader FRestoreDownsamplingColorAndDepthPixelShader",
              "DepthTex ColorTex ColorBias" },
            { "FMemCopyVertexShader",
              "StreamConstant OffsetInVerts" },
            { "FRadialBlurVertexShader",
              "WorldCenterPos" },
            { "FRadialBlurPixelShader FRadialBlurVelocityPixelShader",
              "RadialBlurScale RadialBlurFalloffExp RadialBlurOpacity {S} {P}" },
            { "FScreenPixelShader FSimpleElementHitProxyPixelShader",
              "_Texture" },
            { "FShaderComplexityAccumulatePixelShader",
              "NormalizedComplexity" },
            { "FShaderComplexityApplyPixelShader",
              "{S} ShaderComplexityColors" },
            { "FUberPostProcessBlendPixelShader",
              "PackedParameters MinMaxBlurClamp {S} BlurredImage BlurredImageSeperateBloom DoFBlurBuffer BloomTintAndScreenBlendThreshold SceneShadowsAndDesaturation "
              "SceneInverseHighLights SceneMidTones SceneScaledLuminanceWeights GammaColorScaleAndInverse GammaOverlayColor ColorGradingLUT RenderTargetExtent "
              "LowResSceneBuffer" },
            { "FUberHalfResPixelShader",
              "PackedParameters MinMaxBlurClamp {S} BlurredImage BlurredImageSeperateBloom DoFBlurBuffer BloomTintAndScreenBlendThreshold LowResSceneBuffer "
              "VelocityBuffer ScreenToWorld PrevViewProjMatrix StaticVelocityParameters DynamicVelocityParameters RenderTargetClampParameter "
              "MotionBlurMaskScaleAndBias StepOffsetsOpaque StepWeightsOpaque StepOffsetsTranslucent StepWeightsTranslucent LowResSceneBufferPoint" },
            { "FUberPostProcessVertexShader",
              "SceneCoordinate1ScaleBias SceneCoordinate2ScaleBias SceneCoordinate3ScaleBias" },
            { "FDownsampleDepthVertexShader",
              "HalfSceneColorTexelSize" },
            { "TDownsampleDepthPixelShader",
              "{S}" },
            { "TAmbientOcclusionPixelShaderFDefaultQualityAO",
              "RandomNormalTexture ProjectionScale ProjectionMatrix NoiseScale AmbientOcclusionTexture AOHistoryTexture AOScreenPositionScaleBias ScreenEdgeLimits "
              "OcclusionCalcParameters HaloDistanceScale OcclusionRemapParameters OcclusionFadeoutParameters MaxRadiusTransform" },
            { "FAmbientOcclusionVertexShader",
              "ScreenToView" },
            { "TEdgePreservingFilterPixelShader",
              "AmbientOcclusionTexture AOHistoryTexture AOScreenPositionScaleBias ScreenEdgeLimits FilterParameters CustomParameters" },
            { "FHistoryUpdateVertexShader",
              "ScreenToWorldOffset" },
            { "FStaticHistoryUpdatePixelShader",
              "AmbientOcclusionTexture AOHistoryTexture AOScreenPositionScaleBias ScreenEdgeLimits PrevViewProjMatrix HistoryConvergenceRates" },
            { "TAOMeshVertexShader",
              "SHAPE PrevViewProjectionMatrix PreviousLocalToWorld" },
            { "TAOApplyPixelShader",
              "AmbientOcclusionTexture AOHistoryTexture AOScreenPositionScaleBias ScreenEdgeLimits OcclusionColor FogInScattering TargetSize InvEncodePower "
              "FogFactorTexture {S}" },
            { "FSimpleElementPixelShader",
              "_Texture TextureComponentReplicate TextureComponentReplicateAlpha" },
            { "FSimpleElementGammaPixelShader",
              "_Texture TextureComponentReplicate TextureComponentReplicateAlpha Gamma" },
            { "FSimpleElementMaskedGammaPixelShader",
              "_Texture TextureComponentReplicate TextureComponentReplicateAlpha Gamma ClipRef" },
            { "FSimpleElementDistanceFieldGammaPixelShader",
              "_Texture TextureComponentReplicate TextureComponentReplicateAlpha Gamma ClipRef SmoothWidth EnableShadow ShadowDirection ShadowColor ShadowSmoothWidth "
              "EnableGlow GlowColor GlowOuterRadius GlowInnerRadius" },
            { "THeightFogVertexShader",
              "ScreenPositionScaleBias FogMinHeight FogMaxHeight ScreenToWorld" },
            { "FExponentialHeightFogPixelShader",
              "{S} CameraWorldPosition ExponentialFogParameters ExponentialFogColor LightInscatteringColor ExponentialFogLightVector FogClipDistance" },
            { "THeightFogPixelShader",
              "{S} FogDistanceScale FogExtinctionDistance FogInScattering FogStartDistance FogMinStartDistance EncodePower FogNearPower FogClipDistance" },
            { "TFogIntegralPixelShader",
              "{P} DepthFilterSampleOffsets ScreenToWorld FogCameraPosition FaceScale FirstDensityFunctionParameters SecondDensityFunctionParameters StartDistance "
              "InvMaxIntegral" },
            { "FFogVolumeApplyPixelShader",
              "MaxIntegral {P} AccumulatedFrontfacesLineIntegralTexture AccumulatedBackfacesLineIntegralTexture" },
            { "THiSampleBlurFilterPixelShader",
              "FilterTexture Offset SampleIntensityDecrease" },
            { "FHitMaskVertexShader",
              "SHAPE {V} PixelCenterOffset" },
            { "FHitMaskPixelShader",
              "{P} HitStartLocation HitLocation HitRadius HitCullDistance HitCullNormal CurrentMaskTexture" },
            { "FLightFunctionPixelShader",
              "SceneColorTexture SceneDepthTexture MinZ_MaxZRatio ScreenPositionScaleBias ScreenToLight GreyscaleFactor {P}" },
            { "FDownsampleLightShaftsVertexShader",
              "ScreenToWorld" },
            { "TDownsampleLightShaftsPixelShader",
              "TextureSpaceBlurOrigin WorldSpaceBlurOriginAndRadius WorldSpaceCameraPositionAndDistance UVMinMax AspectRatioAndInvAspectRatio LightShaftParameters "
              "BloomTintAndThreshold BloomScreenBlendThreshold DistanceFade SourceTexture SampleOffsets {S} SmallSceneColorTexture" },
            { "FBlurLightShaftsPixelShader",
              "TextureSpaceBlurOrigin WorldSpaceBlurOriginAndRadius WorldSpaceCameraPositionAndDistance UVMinMax AspectRatioAndInvAspectRatio LightShaftParameters "
              "BloomTintAndThreshold BloomScreenBlendThreshold DistanceFade SourceTexture BlurPassIndex" },
            { "FApplyLightShaftsVertexShader",
              "SourceTextureScaleBias SceneColorScaleBias" },
            { "FApplyLightShaftsPixelShader",
              "TextureSpaceBlurOrigin WorldSpaceBlurOriginAndRadius WorldSpaceCameraPositionAndDistance UVMinMax AspectRatioAndInvAspectRatio LightShaftParameters "
              "BloomTintAndThreshold BloomScreenBlendThreshold DistanceFade SourceTexture {S} SmallSceneColorTexture" },
            { "VisualizeTexturePixelShader",
              "VisualizeTexture VisualizeParam" },
            { "TFilterPixelShader",
              "FilterTexture SampleWeights SampleMaskRect MaskStrength - - - - PartialPostProcessMask UNUSED" },
            { "TFilterPixelShaderDepthInAlpha",
              "FilterTexture SampleWeights SampleMaskRect MaskStrength - - - - PartialPostProcessMask UNUSED {S}" },
            { "FHitProxyPixelShader",
              "{P} HitProxyId" },
            { "SceneCaptureDepthActorPixelShader",
              "SceneColorTexture SceneDepthTexture" },
            { "FGammaCorrectionPixelShader",
              "SceneColorTexture InverseGamma ColorScale OverlayColor" },
            { "FDownsampleSceneDepthPixelShader",
              "ProjectionScaleBias SourceTexelOffsets01 SourceTexelOffsets23 {S}" },
            { "TShadowDepthVertexShader",
              "SHAPE {V} ProjectionMatrix InvMaxSubjectDepth DepthBias bClampToNearPlane" },
            { "TShadowDepthPixelShader",
              "{P} InvMaxSubjectDepth DepthBias" },
            { "TShadowProjectionPixelShader",
              "{S} ScreenToShadowMatrix ShadowDepthTexture SampleOffsets ShadowBufferSizeAndSoftTransitionScale ShadowFadeFraction" },
            { "FModShadowMeshVertexShader",
              "SHAPE {V} LightPosition" },
            { "FModShadowMeshPixelShader",
              "{P} AttenAllowed" },
            { "FTextureDensityPixelShader",
              "{P} TextureDensityParameters TextureLookupInfo" },
            { "FVelocityVertexShader",
              "SHAPE {V} PrevViewProjectionMatrix PreviousLocalToWorld StretchTimeScale" },
            { "FVelocityPixelShader",
              "{P} VelocityScaleOffset IndividualVelocityScale" },
            { "FApplyForcePixelShader",
              "ForcePosition ForceRadius ForceMagnitude PreviousHeights1" },
            { "FFluidSimulatePixelShader",
              "CellSize DampFactor TravelSpeed PreviousOffset1 PreviousOffset2 PreviousHeights1 PreviousHeights2" },
            { "FFluidNormalPixelShader",
              "CellSize HeightScale HeightTexture SplineMargin" },
            { "FFluidApplyPixelShader",
              "HeightTexture NormalTexture" },
            { "FGFxFilterPixelShader",
              "tex texscale srctex srctexscale cxmul scolor cxadd scolor2 InverseGamma cxmul1 fsize offset" },
            { "FGFxPixelShader",
              "TextureImage TextureImage2 TextureImage3 TextureImage4 ConstantColor ColorScale ColorBias InverseGamma DFWidth DFShadowWidth DFShadowOffset DFShadowEnable DFShadowColor DFGlowRadius "
              "DFGlowEnable DFGlowColor" },
            { "FGFxVertexShader",
              "Transform TextureMatrix TextureMatrix2" },
            { "FPS3VideoPlayerPixelShader",
              "SceneColorTexture InverseGamma ColorScale OverlayColor ScreenMovieResolution Stereo3DMode" },
            { "FXboxVideoPlayerPixelShader",
              "VideoYLuminance VideoUChrominance VideoVChrominance InverseGamma ColorScale OverlayColor TextureSize Stereo3DMode ScreenMovieResolution" },
        };

        constexpr Row kShapes[] = {
            { "FGPUSkinVertexFactory FGPUSkinMorphVertexFactory",
              "LocalToWorld WorldToLocal BoneMatrices MaxBoneInfluences MeshOrigin MeshExtension" },
            { "FGPUSkinDecalVertexFactory FGPUSkinMorphDecalVertexFactory",
              "LocalToWorld WorldToLocal BoneMatrices MaxBoneInfluences MeshOrigin MeshExtension BoneToDecalRow0 BoneToDecalRow1 DecalLocation" },
            { "FInstancedStaticMeshVertexFactory",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal InstancedViewTranslation InstancingParameters" },
            { "FLocalDecalVertexFactory",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal DecalMatrix DecalLocation DecalOffset DecalLocalBinormal DecalLocalTangent DecalLocalNormal "
              "DecalBlendInterval" },
            { "FLocalVertexFactory FLocalVertexFactoryApex",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal" },
            { "FSplineMeshVertexFactory",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal SplineStartPos SplineStartTangent SplineStartRoll SplineStartScale SplineStartOffset "
              "SplineEndPos SplineEndTangent SplineEndRoll SplineEndScale SplineEndOffset SplineXDir SmoothInterpRollScale MeshMinZ MeshRangeZ" },
            { "FParticleBeamTrailVertexFactory FParticleBeamTrailDynamicParameterVertexFactory",
              "CameraWorldPosition CameraRight CameraUp ScreenAlignment LocalToWorld" },
            { "FParticleInstancedMeshVertexFactory",
              "InvNumVerticesPerInstance NumVerticesPerInstance InstancedPreViewTranslation" },
            { "FParticleSubUVVertexFactory FParticleSubUVDynamicParameterVertexFactory FParticleVertexFactory FParticleDynamicParameterVertexFactory",
              "CameraWorldPosition CameraRight CameraUp ScreenAlignment LocalToWorld AxisRotationVectorSourceIndex AxisRotationVectors ParticleUpRightResultScalars "
              "NormalsType NormalsSphereCenter NormalsCylinderUnitDirection" },
            { "FFoliageVertexFactory",
              "InvNumVerticesPerInstance NumVerticesPerInstance" },
            { "FLensFlareVertexFactory",
              "CameraRight CameraUp LocalToWorld" },
            { "FFluidVertexFactory FFluidTessellationVertexFactory",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal GridSize TessellationParameters Heightmap TessellationFactors1 TessellationFactors2 "
              "TexcoordScaleBias SplineParameters" },
            { "FLandscapeVertexFactory",
              "LocalToWorld WorldToLocal HeightmapUVScaleBias WeightmapUVScaleBias HeightmapTexture LodValues LodDistancesValues SectionSizeQuadsLayerUVPan "
              "HeightmapLodBias" },
            { "FTerrainVertexFactory FTerrainMorphVertexFactory FTerrainFullMorphVertexFactory",
              "LocalToWorld WorldToLocal LocalToView TerrainLightmapCoordinateScaleBias TessellationInterpolation InvMaxTesselationLevel_ZScale "
              "InvTerrainSize_SectionBase UNUSED TessellationDistanceScale TessInterpDistanceValues TerrainLayerCoordinateOffset" },
            { "FTerrainDecalVertexFactory FTerrainMorphDecalVertexFactory FTerrainFullMorphDecalVertexFactory",
              "LocalToWorld WorldToLocal LocalToView TerrainLightmapCoordinateScaleBias TessellationInterpolation InvMaxTesselationLevel_ZScale "
              "InvTerrainSize_SectionBase UNUSED TessellationDistanceScale TessInterpDistanceValues TerrainLayerCoordinateOffset DecalMatrix DecalLocation "
              "DecalOffset DecalLocalBinormal DecalLocalTangent" },
            { "FGPUSkinVertexFactoryApexDestructible",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal BoneMatrices MeshOrigin MeshExtension" },
            { "FGPUSkinVertexFactoryApexClothing",
              "LocalToWorld LocalToWorldRotDeterminantFlip WorldToLocal BoneMatrices ApexDummy MeshOrigin MeshExtension" },
        };

        const Row* Search(std::span<const Row> rows, std::string_view kind)
        {
            for (const Row& row : rows)
            {
                for (size_t at = row.kinds.find(kind); at != std::string_view::npos; at = row.kinds.find(kind, at + 1))
                {
                    const size_t end = at + kind.size();
                    if ((at == 0 || row.kinds[at - 1] == ' ') && (end == row.kinds.size() || row.kinds[end] == ' '))
                        return &row;
                }
            }
            return nullptr;
        }

        bool TakeStart(std::string_view& text, std::string_view start)
        {
            if (!text.starts_with(start))
                return false;
            text.remove_prefix(start.size());
            return true;
        }

        bool TakeEnd(std::string_view& text, std::string_view end)
        {
            if (!text.ends_with(end))
                return false;
            text.remove_suffix(end.size());
            return true;
        }

        void Join(std::string& names, std::string_view more)
        {
            if (!names.empty() && !more.empty())
                names += ' ';
            names += more;
        }

        // The pass that draws a surface with the light that is stored for it: "TBasePass", then which way its light is stored, then the fog or the sky.
        std::optional<std::string> SurfacePass(std::string_view rest)
        {
            const bool corners = TakeStart(rest, "VertexShader");
            if (!corners && !TakeStart(rest, "PixelShader"))
                return std::nullopt;
            bool fog_volume = false;
            if (corners)
            {
                fog_volume = !TakeEnd(rest, "FNoDensityPolicy");
                if (fog_volume && !TakeEnd(rest, "FConstantDensityPolicy") && !TakeEnd(rest, "FLinearHalfspaceDensityPolicy") && !TakeEnd(rest, "FSphereDensityPolicy")
                    && !TakeEnd(rest, "FConeDensityPolicy"))
                    return std::nullopt;
            }
            else if (!TakeEnd(rest, "NoSkyLight") && !TakeEnd(rest, "SkyLight"))
                return std::nullopt;
            static constexpr Row kCornerLight[] = {
                { "FNoLightMapPolicy FSHLightLightMapPolicyNone", "" },
                { "FDirectionalVertexLightMapPolicy FSimpleVertexLightMapPolicy", "LightMapScale" },
                { "FDirectionalLightMapTexturePolicy FSimpleLightMapTexturePolicy", "LightmapCoordinateScaleBias" },
                { "FDirectionalLightLightMapPolicy FSHLightLightMapPolicy", "LightDirectionAndbDirectional" },
                { "FDynamicallyShadowedMultiTypeLightLightMapPolicy FSHLightAndMultiTypeLightMapPolicy", "LightDirectionAndbDirectional LightPositionAndInvRadius" },
                { "FShadowedDynamicLightDirectionalVertexLightMapPolicy", "LightMapScale LightDirectionAndbDirectional LightPositionAndInvRadius" },
                { "FShadowedDynamicLightDirectionalLightMapTexturePolicy FDistanceFieldShadowedDynamicLightDirectionalLightMapTexturePolicy",
                  "LightmapCoordinateScaleBias ShadowmapCoordinateScaleBias LightDirectionAndbDirectional LightPositionAndInvRadius" },
            };
            static constexpr Row kPixelLight[] = {
                { "FNoLightMapPolicy FDirectionalVertexLightMapPolicy FSimpleVertexLightMapPolicy", "" },
                { "FDirectionalLightMapTexturePolicy FSimpleLightMapTexturePolicy", "LightMapTextures LightMapScale" },
                { "FDirectionalLightLightMapPolicy", "LightColorAndFalloffExponent {D}" },
                { "FSHLightLightMapPolicy", "LightColorAndFalloffExponent {D} WorldIncidentLighting" },
                { "FDynamicallyShadowedMultiTypeLightLightMapPolicy FShadowedDynamicLightDirectionalVertexLightMapPolicy", "{L}" },
                { "FSHLightAndMultiTypeLightMapPolicy", "{L} WorldIncidentLighting" },
                { "FShadowedDynamicLightDirectionalLightMapTexturePolicy", "LightMapTextures LightMapScale ShadowmapCoordinateScaleBias ShadowTexture {L}" },
                { "FDistanceFieldShadowedDynamicLightDirectionalLightMapTexturePolicy",
                  "LightMapTextures LightMapScale DistanceFieldParameters ShadowmapCoordinateScaleBias ShadowTexture {L}" },
            };
            const Row* light = corners ? Search(kCornerLight, rest) : Search(kPixelLight, rest);
            if (!light)
                return std::nullopt;
            std::string names(light->names);
            if (!corners)
            {
                Join(names, "{P} AmbientColorAndSkyFactor UpperSkyColor LowerSkyColor MotionBlurMask");
                return names;
            }
            Join(names, "SHAPE {F} {V}");
            if (fog_volume)
                Join(names, "FirstDensityFunctionParameters SecondDensityFunctionParameters StartDistance FogVolumeBoxMin FogVolumeBoxMax ApproxFogColor");
            Join(names, "PackedParameters MinMaxBlurClamp");
            return names;
        }

        // The pass that adds one light: "TLight", then the type of the light, then how the shadows that are stored for it are.
        std::optional<std::string> LightPass(std::string_view rest)
        {
            const bool corners = TakeStart(rest, "VertexShader");
            if (!corners && !TakeStart(rest, "PixelShader"))
                return std::nullopt;
            const bool fields = TakeEnd(rest, "FSignedDistanceFieldShadowTexturePolicy");
            const bool texture = fields || TakeEnd(rest, "FShadowTexturePolicy");
            if (!texture && !TakeEnd(rest, "FNoStaticShadowingPolicy") && !TakeEnd(rest, "FShadowVertexBufferPolicy"))
                return std::nullopt;
            static constexpr Row kCornerLight[] = {
                { "FDirectionalLightPolicy", "LightDirection" },
                { "FPointLightPolicy FSpotLightPolicy", "LightPositionAndInvRadius" },
                { "FSphericalHarmonicLightPolicy", "" },
            };
            static constexpr Row kPixelLight[] = {
                { "FDirectionalLightPolicy", "LightColorAndFalloffExponent bEnableDistanceShadowFading DistanceFadeParameters" },
                { "FPointLightPolicy", "LightColorAndFalloffExponent" },
                { "FSpotLightPolicy", "SpotAngles SpotDirection LightColorAndFalloffExponent" },
                { "FSphericalHarmonicLightPolicy", "WorldIncidentLighting" },
            };
            const Row* light = corners ? Search(kCornerLight, rest) : Search(kPixelLight, rest);
            if (!light)
                return std::nullopt;
            std::string names(light->names);
            if (corners)
            {
                Join(names, texture ? "LightmapCoordinateScaleBias" : "");
                Join(names, "SHAPE {V}");
                return names;
            }
            Join(names, fields ? "DistanceFieldParameters ShadowTexture" : texture ? "ShadowTexture" : "");
            Join(names, "{P} LightAttenuationTexture {D}");
            return names;
        }

        // The pass that darkens what is in the shadow of a light: how soft it is, then the type of the light.
        std::optional<std::string> ShadowPass(std::string_view rest, bool branching)
        {
            std::string names = branching ? "{S} ScreenToShadowMatrix InvRandomAngleTextureSize ShadowDepthTexture RandomAngleTexture RefiningSampleOffsets EdgeSampleOffsets ShadowBufferSize"
                                          : "{S} ScreenToShadowMatrix ShadowDepthTexture SampleOffsets ShadowBufferSizeAndSoftTransitionScale";
            Join(names, "ShadowFadeFraction ShadowModulateColor ScreenToWorld EmissiveAlphaMaskScale bApplyEmissiveToShadowCoverage");
            if (rest.starts_with("FPointLightPolicy"))
                Join(names, "LightPosition FalloffParameters");
            else if (rest.starts_with("FSpotLightPolicy"))
                Join(names, "LightPosition FalloffParameters SpotDirection SpotAngles");
            else if (!rest.starts_with("FDirectionalLightPolicy"))
                return std::nullopt;
            return names;
        }

        // How many lights of the level a place has, as colors for the people who made it.
        std::optional<std::string> DensityPass(std::string_view rest)
        {
            const bool corners = TakeStart(rest, "VertexShader<");
            if (!corners && !TakeStart(rest, "PixelShader<"))
                return std::nullopt;
            const bool stored = rest != "FNoLightMapPolicy>";
            if (corners)
                return std::string(stored ? "LightmapCoordinateScaleBias SHAPE {V}" : "SHAPE {V}");
            std::string names = stored ? "LightMapTextures LightMapScale" : "";
            Join(names, "{P} LightMapDensityParameters BuiltLightingAndSelectedFlags DensitySelectedColor LightMapResolutionScale LightMapDensityDisplayOptions VertexMappedColor GridTexture");
            return names;
        }

        // What is done to the whole picture at the end. The five digits: drops on the lens, (nothing to be told), a small picture beside it, bloom, (nothing to be told).
        std::optional<std::string> LastPass(std::string_view digits)
        {
            if (digits.size() != 5 || digits.find_first_not_of("01") != std::string_view::npos)
                return std::nullopt;
            const bool lens = digits[0] == '1', small_picture = digits[2] == '1', bloom = digits[3] == '1';
            std::string names = "{S} SceneShadowsAndDesaturation SceneInverseHighLights SceneMidTones SceneScaledLuminanceWeights GammaColorScaleAndInverse GammaOverlayColor "
                                "ColorGradingLUT RenderTargetExtent";
            Join(names, bloom ? "BlurredImageSeperateBloom" : "-");
            Join(names, lens ? "WetLensTexture" : "-");
            Join(names, "CoordTransform BorderDarkeningParams");
            Join(names, bloom ? "BloomTintAndScreenBlendThreshold" : "-");
            Join(names, small_picture ? "LowResSceneBuffer PackedParameters MinMaxBlurClamp" : "- - -");
            Join(names, "OverlayColor LowResTexturePixelSize BrightnessBoost");
            return names;
        }

        // Mixes one to five tables of colors into one: the first is always the plain one, which has no name.
        std::optional<std::string> ColorTables(std::string_view count)
        {
            if (count.size() != 2 || count[0] < '1' || count[0] > '5' || count[1] != '>')
                return std::nullopt;
            std::string names = "-";
            for (char table = '1'; table < count[0]; table++)
                Join(names, std::string("Texture") + table);
            Join(names, "Weights GammaColorScaleAndInverse GammaOverlayColor ColorGradingLUT RenderTargetExtent SceneShadowsAndDesaturation SceneInverseHighLights SceneMidTones "
                        "SceneScaledLuminanceWeights");
            return names;
        }

        std::optional<std::string> ShortNames(std::string_view kind)
        {
            std::string_view rest = kind;
            if (TakeStart(rest, "TBasePass"))
                return SurfacePass(rest);
            if (TakeStart(rest, "TLightMapDensity"))
                return DensityPass(rest);
            if (rest.starts_with("TLightVertexShader") || rest.starts_with("TLightPixelShader"))
                return LightPass(rest.substr(6));
            if (TakeStart(rest, "TModShadowProjectionPixelShader"))
                return ShadowPass(rest, false);
            if (TakeStart(rest, "TBranchingPCFModProjectionPixelShader"))
                return ShadowPass(rest, true);
            if (TakeStart(rest, "FOurUberPostProcessPixelShader"))
                return LastPass(rest);
            if (TakeStart(rest, "FLUTBlenderPixelShader<"))
                return ColorTables(rest);
            rest = rest.substr(0, rest.find('<'));
            while (TakeEnd(rest, "TRUE") || TakeEnd(rest, "FALSE"))
                continue;
            while (rest.ends_with('0') || rest.ends_with('1'))
                rest.remove_suffix(1);
            const Row* row = rest.empty() ? nullptr : Search(kRows, rest);
            return row ? std::optional(std::string(row->names)) : std::nullopt;
        }
    }

    std::optional<std::string> ShaderParameterNames(std::string_view kind)
    {
        std::optional<std::string> names = ShortNames(kind);
        if (!names)
            return names;
        static constexpr std::pair<std::string_view, std::string_view> kGroups[] = {
            { "{L}", kAnyLight }, { "{P}", kPixels }, { "{V}", kCorners }, { "{S}", kScene }, { "{F}", kFog }, { "{D}", kShadow }, // a group after those that hold it
        };
        for (const auto& [mark, group] : kGroups)
        {
            for (size_t at = names->find(mark); at != std::string::npos; at = names->find(mark, at + group.size()))
                names->replace(at, mark.size(), group);
        }
        return names;
    }

    std::string_view ShapeParameterNames(std::string_view kind)
    {
        const Row* row = kind.empty() ? nullptr : Search(kShapes, kind);
        return row ? row->names : std::string_view{};
    }
}
