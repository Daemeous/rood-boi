/* Shared particle allocation and update lifecycle; include after particleSetup.h. */

int VS_PARTICLE_DISPATCH_FUNCTION(func_800D4910_t* arg0, u_int arg1, int arg2)
{
    vs_effects_ParticleDefinition* temp_s2;
    int var_a0;
    short var_v0;
    vs_effects_ParticleEmitterScratch* a2 = &pc_effect_scratch;
    func_800FA098_arg3* temp_s1 = arg0->unk8;
    vs_effects_EffectInstance* temp_s0 = vs_effects_currentInstance;
    int s3 = 1;

    switch (arg1) {
    case 1:
#ifdef VS_PARTICLE_UNTEXTURED
        /* This variant uses only the state prefix, without texture animation. */
        temp_s1 = vs_main_allocHeapR(PSX_OFFSET(func_800FA098_arg3, textureAnimation, 0x10));
#else
        temp_s1 = vs_main_allocHeapR(PSX_SIZE(func_800FA098_arg3, 0x30));
#endif
        arg0->unk8 = temp_s1;
        temp_s1->definitionIndex = arg2 >> 8;
        temp_s1->lifetime = arg2;
        temp_s1->age = 0;
        temp_s1->cooldown = 0;
        temp_s2 = &vs_effects_package->block5Data->definitions[temp_s1->definitionIndex];

        var_v0 = temp_s2->unkC0[1];
        if (temp_s2->unkC0[1] < temp_s2->unkC0[0]) {
            var_v0 = temp_s2->unkC0[0];
        }

        var_a0 = var_v0;

        if (var_a0 >= 9) {
            var_a0 = 8;
        }

        temp_s1->controlPoints = vs_main_allocHeapR(var_a0 << 5);
#ifndef VS_PARTICLE_UNTEXTURED
        vs_effects_clearTextureAnimation((int*)(&temp_s1->textureAnimation));
        vs_effects_restartTextureAnimation(&temp_s1->textureAnimation, temp_s2->unk1, temp_s2->unk0);
#endif
        break;

    case 2:
        temp_s2 = &vs_effects_package->block5Data->definitions[temp_s1->definitionIndex];
#ifdef VS_PARTICLE_UNTEXTURED
        a2->flags = temp_s2->flags & 0x3FFFFFF;
#else
        a2->flags = temp_s2->flags;
#endif
        temp_s1->count = func_800CFE1C(
            temp_s2->unkC0, vs_battle_sampleCurve(temp_s2->unk16, temp_s1->age));

        if (temp_s1->count >= 9) {
            temp_s1->count = 8;
        }

        if (temp_s1->cooldown <= 0) {
            VS_PARTICLE_ORIGIN_FUNCTION(temp_s2, a2, temp_s0, temp_s1);
            VS_PARTICLE_TARGET_FUNCTION(temp_s2, a2, temp_s0, temp_s1);
            temp_s1->cooldown = temp_s2->unk34[5][2];
        }

        temp_s1->cooldown = (temp_s1->cooldown - 1);

        VS_PARTICLE_CONTROL_FUNCTION(temp_s2, a2, temp_s0, temp_s1);
        VS_PARTICLE_RENDER_FUNCTION(temp_s2, a2, temp_s0, temp_s1);

        ++temp_s1->age;

        if (temp_s1->lifetime != 0) {
            --temp_s1->lifetime;
            if (!temp_s1->lifetime) {
                vs_main_freeHeapR(temp_s1->controlPoints);
                s3 = 0;
            }
        }
        break;

    case 3:
        temp_s1->lifetime = 1;
        break;

    case 4:
        vs_main_freeHeapR(temp_s1->controlPoints);
        s3 = 0;
        break;
    }

    return s3;
}

#undef VS_PARTICLE_ORIGIN_FUNCTION
#undef VS_PARTICLE_TARGET_FUNCTION
#undef VS_PARTICLE_CONTROL_FUNCTION
#undef VS_PARTICLE_RENDER_FUNCTION
#undef VS_PARTICLE_DISPATCH_FUNCTION
#undef VS_PARTICLE_CORNER_STATE

#undef VS_PARTICLE_UNTEXTURED
