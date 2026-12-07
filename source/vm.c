// SPDX-License-Identifier: GPL-2.0-only
// The cheat VM. Opcode encodings and behavior follow Atmosphère's
// dmnt_cheat_vm.cpp (Atmosphère is GPLv2); this is an independent
// implementation of that behavior, with these differences:
//  - memory goes through the environment's checked accessors;
//  - an instruction budget stops a program that does not end;
//  - pause/resume (FF0/FF1) do nothing.
#include "vm.h"

enum {
    Op_StoreStatic = 0x0,
    Op_BeginConditional = 0x1,
    Op_EndConditional = 0x2,
    Op_ControlLoop = 0x3,
    Op_LoadRegisterStatic = 0x4,
    Op_LoadRegisterMemory = 0x5,
    Op_StoreStaticToAddress = 0x6,
    Op_PerformArithmeticStatic = 0x7,
    Op_BeginKeypressConditional = 0x8,
    Op_PerformArithmeticRegister = 0x9,
    Op_StoreRegisterToAddress = 0xA,
    Op_BeginRegisterConditional = 0xC0,
    Op_SaveRestoreRegister = 0xC1,
    Op_SaveRestoreRegisterMask = 0xC2,
    Op_ReadWriteStaticRegister = 0xC3,
    Op_BeginExtendedKeypressConditional = 0xC4,
    Op_PauseProcess = 0xFF0,
    Op_ResumeProcess = 0xFF1,
    Op_DebugLog = 0xFFF,
};

#define VM_BUDGET 2000000

typedef struct {
    u32 type;
    bool begin_conditional;
    u32 width;      // T
    u32 mem;        // M
    u32 reg;        // primary register
    u32 reg2;       // secondary register (offset/source/address)
    u32 reg3;       // tertiary register
    u32 mode;       // load_from_reg, math type, offset type, comparison type, op type
    u32 cond;       // C
    bool flag;      // include offset reg, increment, is_else, start_loop, has immediate, auto repeat
    bool flag2;     // offset enable (op 6)
    u64 rel;        // relative address
    u64 value;      // immediate value / key mask / loop count
} Opcode;

/// Reads the next dword; false at the end of the program.
static bool nextDword(const u32* program, size_t length, size_t* ip, u32* out) {
    if (*ip >= length)
        return false;
    *out = program[(*ip)++];
    return true;
}

/// GetNextVmInt: one dword, truncated to the width, or two for width 8.
static bool nextVmInt(const u32* program, size_t length, size_t* ip, u32 width, u64* out) {
    u32 first;
    if (!nextDword(program, length, ip, &first))
        return false;
    switch (width) {
        case 1: *out = (u8)first; break;
        case 2: *out = (u16)first; break;
        case 4: *out = first; break;
        case 8: {
            u32 second;
            if (!nextDword(program, length, ip, &second))
                return false;
            *out = ((u64)first << 32) | second;
            break;
        }
        default: *out = 0; break;
    }
    return true;
}

static bool decode(const u32* program, size_t length, size_t* ip, Opcode* op) {
    u32 fd, dw;
    memset(op, 0, sizeof(*op));
    if (!nextDword(program, length, ip, &fd))
        return false;
    u32 type = (fd >> 28) & 0xF;
    if (type >= 0xC)
        type = (type << 4) | ((fd >> 24) & 0xF);
    if (type >= 0xF0)
        type = (type << 4) | ((fd >> 20) & 0xF);
    op->type = type;
    op->begin_conditional = type == Op_BeginConditional || type == Op_BeginKeypressConditional ||
                            type == Op_BeginRegisterConditional ||
                            type == Op_BeginExtendedKeypressConditional;

    switch (type) {
        case Op_StoreStatic:
            // 0TMR00AA AAAAAAAA VVVVVVVV (VVVVVVVV)
            op->width = (fd >> 24) & 0xF;
            op->mem = (fd >> 20) & 0xF;
            op->reg = (fd >> 16) & 0xF;
            if (!nextDword(program, length, ip, &dw))
                return false;
            op->rel = ((u64)(fd & 0xFF) << 32) | dw;
            return nextVmInt(program, length, ip, op->width, &op->value);
        case Op_BeginConditional:
            // 1TMCXrAA AAAAAAAA VVVVVVVV (VVVVVVVV)
            op->width = (fd >> 24) & 0xF;
            op->mem = (fd >> 20) & 0xF;
            op->cond = (fd >> 16) & 0xF;
            op->flag = ((fd >> 12) & 0xF) != 0;
            op->reg2 = (fd >> 8) & 0xF;
            if (!nextDword(program, length, ip, &dw))
                return false;
            op->rel = ((u64)(fd & 0xFF) << 32) | dw;
            return nextVmInt(program, length, ip, op->width, &op->value);
        case Op_EndConditional:
            // 20000000 end, 21000000 else
            op->flag = ((fd >> 24) & 0xF) == 1;
            return true;
        case Op_ControlLoop:
            // 300R0000 VVVVVVVV start, 310R0000 end
            op->flag = ((fd >> 24) & 0xF) == 0;
            op->reg = (fd >> 16) & 0xF;
            if (op->flag) {
                if (!nextDword(program, length, ip, &dw))
                    return false;
                op->value = dw;
            }
            return true;
        case Op_LoadRegisterStatic: {
            // 400R0000 VVVVVVVV VVVVVVVV
            u32 hi, lo;
            op->reg = (fd >> 16) & 0xF;
            if (!nextDword(program, length, ip, &hi) || !nextDword(program, length, ip, &lo))
                return false;
            op->value = ((u64)hi << 32) | lo;
            return true;
        }
        case Op_LoadRegisterMemory:
            // 5TMRIsAA AAAAAAAA
            op->width = (fd >> 24) & 0xF;
            op->mem = (fd >> 20) & 0xF;
            op->reg = (fd >> 16) & 0xF;
            op->mode = (fd >> 12) & 0xF;
            op->reg2 = (fd >> 8) & 0xF;
            if (!nextDword(program, length, ip, &dw))
                return false;
            op->rel = ((u64)(fd & 0xFF) << 32) | dw;
            return true;
        case Op_StoreStaticToAddress: {
            // 6T0RIor0 VVVVVVVV VVVVVVVV
            u32 hi, lo;
            op->width = (fd >> 24) & 0xF;
            op->reg = (fd >> 16) & 0xF;
            op->flag = ((fd >> 12) & 0xF) != 0;
            op->flag2 = ((fd >> 8) & 0xF) != 0;
            op->reg2 = (fd >> 4) & 0xF;
            if (!nextDword(program, length, ip, &hi) || !nextDword(program, length, ip, &lo))
                return false;
            op->value = ((u64)hi << 32) | lo;
            return true;
        }
        case Op_PerformArithmeticStatic:
            // 7T0RC000 VVVVVVVV
            op->width = (fd >> 24) & 0xF;
            op->reg = (fd >> 16) & 0xF;
            op->mode = (fd >> 12) & 0xF;
            if (!nextDword(program, length, ip, &dw))
                return false;
            op->value = dw;
            return true;
        case Op_BeginKeypressConditional:
            // 8kkkkkkk
            op->value = fd & 0x0FFFFFFF;
            return true;
        case Op_PerformArithmeticRegister:
            // 9TCRSIs0 (VVVVVVVV (VVVVVVVV))
            op->width = (fd >> 24) & 0xF;
            op->mode = (fd >> 20) & 0xF;
            op->reg = (fd >> 16) & 0xF;
            op->reg2 = (fd >> 12) & 0xF;
            op->flag = ((fd >> 8) & 0xF) != 0;
            if (op->flag)
                return nextVmInt(program, length, ip, op->width, &op->value);
            op->reg3 = (fd >> 4) & 0xF;
            return true;
        case Op_StoreRegisterToAddress:
            // ATSRIOxa (aaaaaaaa)
            op->width = (fd >> 24) & 0xF;
            op->reg = (fd >> 20) & 0xF;  // source
            op->reg2 = (fd >> 16) & 0xF; // address
            op->flag = ((fd >> 12) & 0xF) != 0;
            op->mode = (fd >> 8) & 0xF;
            switch (op->mode) {
                case 0: break;
                case 1: op->reg3 = fd & 0xF; break;
                case 2:
                    if (!nextDword(program, length, ip, &dw))
                        return false;
                    op->rel = ((u64)(fd & 0xF) << 32) | dw;
                    break;
                case 3: op->mem = (fd >> 4) & 0xF; break;
                case 4:
                case 5:
                    op->mem = (fd >> 4) & 0xF;
                    if (!nextDword(program, length, ip, &dw))
                        return false;
                    op->rel = ((u64)(fd & 0xF) << 32) | dw;
                    break;
                default: op->mode = 0; break;
            }
            return true;
        case Op_BeginRegisterConditional:
            // C0TcSX##...
            op->width = (fd >> 20) & 0xF;
            op->cond = (fd >> 16) & 0xF;
            op->reg = (fd >> 12) & 0xF;
            op->mode = (fd >> 8) & 0xF;
            switch (op->mode) {
                case 0: // C0TcS0Ma aaaaaaaa
                    op->mem = (fd >> 4) & 0xF;
                    if (!nextDword(program, length, ip, &dw))
                        return false;
                    op->rel = ((u64)(fd & 0xF) << 32) | dw;
                    break;
                case 1: // C0TcS1Mr
                    op->mem = (fd >> 4) & 0xF;
                    op->reg3 = fd & 0xF;
                    break;
                case 2: // C0TcS2Ra aaaaaaaa
                    op->reg2 = (fd >> 4) & 0xF;
                    if (!nextDword(program, length, ip, &dw))
                        return false;
                    op->rel = ((u64)(fd & 0xF) << 32) | dw;
                    break;
                case 3: // C0TcS3Rr
                    op->reg2 = (fd >> 4) & 0xF;
                    op->reg3 = fd & 0xF;
                    break;
                case 4: // C0TcS400 VVVVVVVV (VVVVVVVV)
                    return nextVmInt(program, length, ip, op->width, &op->value);
                case 5: // C0TcS5X0
                    op->reg2 = (fd >> 4) & 0xF;
                    break;
                default: break;
            }
            return true;
        case Op_SaveRestoreRegister:
            // C10D0Sx0
            op->reg = (fd >> 16) & 0xF;
            op->reg2 = (fd >> 8) & 0xF;
            op->mode = (fd >> 4) & 0xF;
            return true;
        case Op_SaveRestoreRegisterMask:
            // C2x0XXXX
            op->mode = (fd >> 20) & 0xF;
            op->value = fd & 0xFFFF;
            return true;
        case Op_ReadWriteStaticRegister:
            // C3000XXx
            op->value = (fd >> 4) & 0xFF;
            op->reg = fd & 0xF;
            return true;
        case Op_BeginExtendedKeypressConditional: {
            // C4r00000 kkkkkkkk kkkkkkkk
            u32 hi, lo;
            op->flag = ((fd >> 20) & 0xF) != 0;
            if (!nextDword(program, length, ip, &hi) || !nextDword(program, length, ip, &lo))
                return false;
            op->value = ((u64)hi << 32) | lo;
            return true;
        }
        case Op_PauseProcess:
        case Op_ResumeProcess:
            return true;
        case Op_DebugLog:
            // FFFTIX##
            op->width = (fd >> 16) & 0xF;
            op->cond = (fd >> 12) & 0xF; // log id
            op->mode = (fd >> 8) & 0xF;
            switch (op->mode) {
                case 0:
                case 2:
                    op->mem = (fd >> 4) & 0xF; // memory type, or address register
                    op->reg2 = (fd >> 4) & 0xF;
                    if (!nextDword(program, length, ip, &dw))
                        return false;
                    op->rel = ((u64)(fd & 0xF) << 32) | dw;
                    break;
                case 1:
                case 3:
                    op->mem = (fd >> 4) & 0xF;
                    op->reg2 = (fd >> 4) & 0xF;
                    op->reg3 = fd & 0xF;
                    break;
                case 4:
                    op->reg = (fd >> 4) & 0xF;
                    break;
                default: break;
            }
            return true;
        default:
            return false;
    }
}

void kcVmInit(KcVm* vm) {
    memset(vm, 0, sizeof(*vm));
}

size_t kcVmValidate(const u32* program, size_t length) {
    size_t ip = 0;
    while (ip < length) {
        const size_t at = ip;
        Opcode op;
        if (!decode(program, length, &ip, &op))
            return at;
    }
    return length;
}

static u64 address(const KcVmMetadata* m, u32 mem, u64 rel) {
    switch (mem) {
        case KcVmMem_Heap: return m->heap_base + rel;
        case KcVmMem_Alias: return m->alias_base + rel;
        case KcVmMem_Aslr: return m->aslr_base + rel;
        case KcVmMem_NonRelative: return rel;
        case KcVmMem_MainNso:
        default: return m->main_base + rel;
    }
}

static u64 truncate(u64 v, u32 width) {
    switch (width) {
        case 1: return (u8)v;
        case 2: return (u16)v;
        case 4: return (u32)v;
        default: return v;
    }
}

static bool validWidth(u32 width) {
    return width == 1 || width == 2 || width == 4 || width == 8;
}

static void writeValue(KcVmEnv* env, u64 addr, u64 value, u32 width) {
    if (validWidth(width))
        env->write(env, addr, &value, width); // little endian: the low bytes
}

static u64 readValue(KcVmEnv* env, u64 addr, u32 width) {
    u64 v = 0;
    if (validWidth(width))
        env->read(env, addr, &v, width);
    return v;
}

static bool compare(u32 cond, u64 a, u64 b) {
    switch (cond) {
        case 1: return a > b;
        case 2: return a >= b;
        case 3: return a < b;
        case 4: return a <= b;
        case 5: return a == b;
        case 6: return a != b;
        default: return false;
    }
}

static u64 shiftLeft(u64 v, u64 n) {
    return n >= 64 ? 0 : v << n;
}

static u64 shiftRight(u64 v, u64 n) {
    return n >= 64 ? 0 : v >> n;
}

/// Skips to the end of the current conditional block, or to its else when
/// is_if. Returns false at depth 0, which Atmosphère treats as fatal.
static bool skipConditional(KcVm* vm, bool is_if) {
    if (vm->condition_depth == 0)
        return false;
    const size_t desired = vm->condition_depth - 1;
    Opcode op;
    while (vm->condition_depth > desired && decode(vm->program, vm->length, &vm->ip, &op)) {
        if (op.begin_conditional) {
            vm->condition_depth++;
        } else if (op.type == Op_EndConditional) {
            if (!op.flag)
                vm->condition_depth--;
            else if (is_if && vm->condition_depth - 1 == desired)
                break;
        }
    }
    return true;
}

static u64 floatOp(u32 mode, u64 a, u64 b, u32 width) {
    if (width == 4) {
        float x, y, r = 0;
        u32 ua = (u32)a, ub = (u32)b, ur;
        memcpy(&x, &ua, 4);
        memcpy(&y, &ub, 4);
        switch (mode) {
            case 10: r = x + y; break;
            case 11: r = x - y; break;
            case 12: r = x * y; break;
            case 13: r = x / y; break;
        }
        memcpy(&ur, &r, 4);
        return ur;
    }
    if (width == 8) {
        double x, y, r = 0;
        u64 ur;
        memcpy(&x, &a, 8);
        memcpy(&y, &b, 8);
        switch (mode) {
            case 10: r = x + y; break;
            case 11: r = x - y; break;
            case 12: r = x * y; break;
            case 13: r = x / y; break;
        }
        memcpy(&ur, &r, 8);
        return ur;
    }
    return 0;
}

KcVmResult kcVmExecute(KcVm* vm, const u32* program, size_t length,
                       const KcVmMetadata* meta, KcVmEnv* env, u64 keys_held) {
    memset(vm->registers, 0, sizeof(vm->registers));
    memset(vm->saved, 0, sizeof(vm->saved));
    memset(vm->loop_tops, 0, sizeof(vm->loop_tops));
    vm->ip = 0;
    vm->condition_depth = 0;
    vm->program = program;
    vm->length = length;

    KcVmResult result = KcVmResult_Ok;
    u64* r = vm->registers;
    u32 budget = VM_BUDGET;
    for (;;) {
        if (!budget--) {
            result = KcVmResult_Budget;
            break;
        }
        vm->current_opcode = vm->ip;
        Opcode op;
        if (!decode(program, length, &vm->ip, &op)) {
            if (vm->current_opcode < length) {
                result = KcVmResult_InvalidOpcode;
                vm->error_ip = vm->current_opcode;
            }
            break;
        }
        if (op.begin_conditional)
            vm->condition_depth++;

        bool skip_ok = true;
        switch (op.type) {
            case Op_StoreStatic:
                writeValue(env, address(meta, op.mem, op.rel + r[op.reg]), op.value, op.width);
                break;
            case Op_BeginConditional: {
                const u64 rel = op.flag ? r[op.reg2] + op.rel : op.rel;
                const u64 v = readValue(env, address(meta, op.mem, rel), op.width);
                if (!compare(op.cond, v, op.value))
                    skip_ok = skipConditional(vm, true);
                break;
            }
            case Op_EndConditional:
                if (op.flag)
                    skip_ok = skipConditional(vm, false);
                else if (vm->condition_depth > 0)
                    vm->condition_depth--;
                break;
            case Op_ControlLoop:
                if (op.flag) {
                    r[op.reg] = op.value;
                    vm->loop_tops[op.reg] = vm->ip;
                } else {
                    r[op.reg]--;
                    if (r[op.reg] != 0)
                        vm->ip = vm->loop_tops[op.reg];
                }
                break;
            case Op_LoadRegisterStatic:
                r[op.reg] = op.value;
                break;
            case Op_LoadRegisterMemory: {
                u64 src;
                switch (op.mode) {
                    case 1: src = r[op.reg] + op.rel; break;
                    case 2: src = r[op.reg2] + op.rel; break;
                    case 3: src = address(meta, op.mem, r[op.reg2] + op.rel); break;
                    default: src = address(meta, op.mem, op.rel); break;
                }
                // As Atmosphère: the read replaces only the low bytes.
                if (validWidth(op.width))
                    env->read(env, src, &r[op.reg], op.width);
                break;
            }
            case Op_StoreStaticToAddress: {
                u64 dst = r[op.reg];
                if (op.flag2)
                    dst += r[op.reg2];
                writeValue(env, dst, op.value, op.width);
                if (op.flag)
                    r[op.reg] += op.width;
                break;
            }
            case Op_PerformArithmeticStatic:
                switch (op.mode) {
                    case 0: r[op.reg] += op.value; break;
                    case 1: r[op.reg] -= op.value; break;
                    case 2: r[op.reg] *= op.value; break;
                    case 3: r[op.reg] = shiftLeft(r[op.reg], op.value); break;
                    case 4: r[op.reg] = shiftRight(r[op.reg], op.value); break;
                    default: break;
                }
                r[op.reg] = truncate(r[op.reg], op.width);
                break;
            case Op_BeginKeypressConditional:
                if ((op.value & keys_held) != op.value)
                    skip_ok = skipConditional(vm, true);
                break;
            case Op_PerformArithmeticRegister: {
                const u64 a = r[op.reg2];
                const u64 b = op.flag ? op.value : r[op.reg3];
                u64 res = 0;
                switch (op.mode) {
                    case 0: res = a + b; break;
                    case 1: res = a - b; break;
                    case 2: res = a * b; break;
                    case 3: res = shiftLeft(a, b); break;
                    case 4: res = shiftRight(a, b); break;
                    case 5: res = a & b; break;
                    case 6: res = a | b; break;
                    case 7: res = ~a; break;
                    case 8: res = a ^ b; break;
                    case 9: res = a; break;
                    case 10:
                    case 11:
                    case 12:
                    case 13: res = floatOp(op.mode, a, b, op.width); break;
                    default: res = 0; break;
                }
                r[op.reg] = truncate(res, op.width);
                break;
            }
            case Op_StoreRegisterToAddress: {
                const u64 value = r[op.reg];
                u64 dst = r[op.reg2];
                switch (op.mode) {
                    case 1: dst += r[op.reg3]; break;
                    case 2: dst += op.rel; break;
                    case 3: dst = address(meta, op.mem, r[op.reg2]); break;
                    case 4: dst = address(meta, op.mem, op.rel); break;
                    case 5: dst = address(meta, op.mem, r[op.reg2] + op.rel); break;
                    default: break;
                }
                writeValue(env, dst, value, op.width);
                if (op.flag)
                    r[op.reg2] += op.width;
                break;
            }
            case Op_BeginRegisterConditional: {
                const u64 src = validWidth(op.width) ? truncate(r[op.reg], op.width) : 0;
                u64 against = 0;
                switch (op.mode) {
                    case 0: against = readValue(env, address(meta, op.mem, op.rel), op.width); break;
                    case 1: against = readValue(env, address(meta, op.mem, r[op.reg3]), op.width); break;
                    case 2: against = readValue(env, r[op.reg2] + op.rel, op.width); break;
                    case 3: against = readValue(env, r[op.reg2] + r[op.reg3], op.width); break;
                    case 4: against = op.value; break;
                    case 5: against = validWidth(op.width) ? truncate(r[op.reg2], op.width) : 0; break;
                    default: break;
                }
                if (!compare(op.cond, src, against))
                    skip_ok = skipConditional(vm, true);
                break;
            }
            case Op_SaveRestoreRegister:
                switch (op.mode) {
                    case 3: r[op.reg] = 0; break;
                    case 2: vm->saved[op.reg] = 0; break;
                    case 1: vm->saved[op.reg] = r[op.reg2]; break;
                    default: r[op.reg] = vm->saved[op.reg2]; break;
                }
                break;
            case Op_SaveRestoreRegisterMask:
                for (u32 i = 0; i < KC_VM_REGISTERS; i++) {
                    if (!(op.value & BIT(i)))
                        continue;
                    switch (op.mode) {
                        case 1: vm->saved[i] = r[i]; break;
                        case 2: vm->saved[i] = 0; break;
                        case 3: r[i] = 0; break;
                        default: r[i] = vm->saved[i]; break;
                    }
                }
                break;
            case Op_ReadWriteStaticRegister:
                if (op.value < KC_VM_READABLE_STATIC_REGISTERS)
                    r[op.reg] = vm->statics[op.value];
                else
                    vm->statics[op.value] = r[op.reg];
                break;
            case Op_BeginExtendedKeypressConditional: {
                const bool held = (op.value & keys_held) == op.value;
                const bool was_held = (op.value & vm->keys_old) == op.value;
                if (!held || (!op.flag && was_held))
                    skip_ok = skipConditional(vm, true);
                break;
            }
            case Op_PauseProcess:
            case Op_ResumeProcess:
                break;
            case Op_DebugLog: {
                u64 value = 0;
                switch (op.mode) {
                    case 0: value = readValue(env, address(meta, op.mem, op.rel), op.width); break;
                    case 1: value = readValue(env, address(meta, op.mem, r[op.reg3]), op.width); break;
                    case 2: value = readValue(env, r[op.reg2] + op.rel, op.width); break;
                    case 3: value = readValue(env, r[op.reg2] + r[op.reg3], op.width); break;
                    case 4: value = validWidth(op.width) ? truncate(r[op.reg], op.width) : 0; break;
                    default: break;
                }
                if (env->debug_log)
                    env->debug_log(env, op.cond, value);
                break;
            }
            default:
                break;
        }
        if (!skip_ok) {
            result = KcVmResult_BadCondition;
            vm->error_ip = vm->current_opcode;
            break;
        }
    }
    vm->keys_old = keys_held;
    return result;
}
