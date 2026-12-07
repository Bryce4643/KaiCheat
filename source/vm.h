// SPDX-License-Identifier: GPL-2.0-only
// A cheat virtual machine with the semantics of Atmosphère's dmnt cheat VM,
// so that Switch 1 cheat files behave as they do on Atmosphère.
#pragma once
#include "kc.h"

#define KC_VM_REGISTERS 16
#define KC_VM_STATIC_REGISTERS 0x100
#define KC_VM_READABLE_STATIC_REGISTERS 0x80

typedef enum {
    KcVmMem_MainNso = 0,
    KcVmMem_Heap = 1,
    KcVmMem_Alias = 2,
    KcVmMem_Aslr = 3,
    KcVmMem_NonRelative = 4,
} KcVmMemType;

typedef struct {
    u64 main_base, main_size;
    u64 heap_base, heap_size;
    u64 alias_base, alias_size;
    u64 aslr_base, aslr_size;
} KcVmMetadata;

typedef struct KcVmEnv KcVmEnv;
struct KcVmEnv {
    /// Reads size bytes. Returns false, leaving out unchanged, on failure.
    bool (*read)(KcVmEnv* env, u64 address, void* out, size_t size);
    /// Writes size bytes. The VM's current_opcode tells whose write it is.
    bool (*write)(KcVmEnv* env, u64 address, const void* data, size_t size);
    /// A debug log opcode (FFF).
    void (*debug_log)(KcVmEnv* env, u32 id, u64 value);
    void* user;
};

typedef enum {
    KcVmResult_Ok = 0,
    KcVmResult_InvalidOpcode,  ///< Execution stopped at an opcode that does not decode.
    KcVmResult_BadCondition,   ///< A conditional block was skipped at depth 0.
    KcVmResult_Budget,         ///< Too many instructions; a loop that does not end?
} KcVmResult;

typedef struct {
    u64 registers[KC_VM_REGISTERS];
    u64 saved[KC_VM_REGISTERS];
    u64 statics[KC_VM_STATIC_REGISTERS];
    u64 loop_tops[KC_VM_REGISTERS];
    u64 keys_old;
    size_t ip;
    size_t current_opcode; ///< Index of the opcode being executed.
    size_t condition_depth;
    size_t error_ip;       ///< Where the last error happened.
    const u32* program;
    size_t length;
} KcVm;

void kcVmInit(KcVm* vm);
/// Runs a program once, as Atmosphère runs its program each period.
/// Registers reset every run; static registers persist.
KcVmResult kcVmExecute(KcVm* vm, const u32* program, size_t length,
                       const KcVmMetadata* meta, KcVmEnv* env, u64 keys_held);
/// Checks that a cheat's opcodes all decode. Returns the index of the first
/// one that does not, or length.
size_t kcVmValidate(const u32* program, size_t length);
