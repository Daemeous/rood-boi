.include "macro.inc"

.set noat
.set noreorder

.section .text, "ax"

glabel vs_battle_aiCacheActorAiWorkingState
    addiu   $v0, $zero, 0x10
    lui     $a3, (0x1F8003DC >> 16)
    lui     $a0, %hi(vs_battle_aiActorAiStates)
    addiu   $a0, $a0, %lo(vs_battle_aiActorAiStates)
.L800E65EC:
    sll     $a2, $v0, 2
    addu    $v1, $a0, $a2
    lw      $a1, 0x0($v1)
    addiu   $v0, $v0, -0x1
    addu    $v1, $a3, $a2
    bgez    $v0, .L800E65EC
    sw      $a1, (0x1F80037C & 0xFFFF)($v1)
    lui     $v0, %hi(vs_battle_aiRoomAiState)
    lw      $v0, %lo(vs_battle_aiRoomAiState)($v0)
    lui     $t0, %hi(vs_battle_roomNavigationFloorHeights)
    lw      $t0, %lo(vs_battle_roomNavigationFloorHeights)($t0)
    lui     $t1, %hi(vs_battle_aiTileFlagMap)
    lw      $t1, %lo(vs_battle_aiTileFlagMap)($t1)
    lui     $t2, %hi(vs_battle_roomNavigationOccupancy)
    lw      $t2, %lo(vs_battle_roomNavigationOccupancy)($t2)
    lui     $t3, %hi(vs_battle_roomExitLinks)
    lw      $t3, %lo(vs_battle_roomExitLinks)($t3)
    lui     $t4, %hi(vs_battle_aiSavedMovementRandomState)
    lw      $t4, %lo(vs_battle_aiSavedMovementRandomState)($t4)
    lui     $t5, %hi(vs_battle_aiMovementLookupWord0)
    lw      $t5, %lo(vs_battle_aiMovementLookupWord0)($t5)
    lui     $t6, %hi(vs_battle_aiMovementLookupWord1)
    lw      $t6, %lo(vs_battle_aiMovementLookupWord1)($t6)
    lui     $t7, %hi(vs_battle_aiMovementLookupWord2)
    lw      $t7, %lo(vs_battle_aiMovementLookupWord2)($t7)
    lui     $t8, %hi(vs_battle_aiDirectionDeltas)
    lw      $t8, %lo(vs_battle_aiDirectionDeltas)($t8)
    lui     $t9, %hi(D_800F16F0)
    lw      $t9, %lo(D_800F16F0)($t9)
    lw      $v0, 0x4($v0)
    sw      $t0, (0x1F8003BC & 0xFFFF)($a3)
    sw      $t1, (0x1F8003C0 & 0xFFFF)($a3)
    sw      $t2, (0x1F8003C4 & 0xFFFF)($a3)
    sw      $t3, (0x1F8003F4 & 0xFFFF)($a3)
    sw      $t4, (0x1F8003F8 & 0xFFFF)($a3)
    sw      $t5, (0x1F8003E0 & 0xFFFF)($a3)
    sw      $t6, (0x1F8003E4 & 0xFFFF)($a3)
    sw      $t7, (0x1F8003E8 & 0xFFFF)($a3)
    sw      $t8, (0x1F8003EC & 0xFFFF)($a3)
    sw      $t9, (0x1F8003F0 & 0xFFFF)($a3)
    jr      $ra
    sw      $v0, (0x1F8003DC & 0xFFFF)($a3)
endlabel vs_battle_aiCacheActorAiWorkingState
