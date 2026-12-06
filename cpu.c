#include "cpu_common.h"

#include <stdint.h>

/* The CPU fields below carry values from one sequential stage to the next. */

static int valid_reg(int reg)
{
    return reg >= RAX && reg <= RNONE;
}

static int valid_fun(int icode, int ifun)
{
    switch (icode) {
    case I_HALT:
    case I_NOP:
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_CALL:
    case I_RET:
    case I_PUSHQ:
    case I_POPQ:
        return ifun == 0;
    case I_RRMOVQ:
    case I_JMP:
        return ifun >= 0 && ifun <= 6;
    case I_ALU:
        return ifun >= 0 && ifun <= 3;
    default:
        return 0;
    }
}

static int needs_regids(int icode)
{
    return icode == I_RRMOVQ || icode == I_IRMOVQ ||
           icode == I_RMMOVQ || icode == I_MRMOVQ ||
           icode == I_ALU || icode == I_PUSHQ || icode == I_POPQ;
}

static int needs_valC(int icode)
{
    return icode == I_IRMOVQ || icode == I_RMMOVQ ||
           icode == I_MRMOVQ || icode == I_JMP || icode == I_CALL;
}

void fetch(CPU *cpu)
{
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK) return;

    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 0xF);
    cpu->rA = RNONE;
    cpu->rB = RNONE;

    if (!valid_fun(cpu->icode, cpu->ifun)) {
        cpu->stat = INS;
        return;
    }

    unsigned length = 1;
    if (needs_regids(cpu->icode)) {
        uint64_t regbyte = read_mem(cpu, cpu->pc + length, 1);
        if (cpu->stat != AOK) return;
        cpu->rA = (int)(regbyte >> 4);
        cpu->rB = (int)(regbyte & 0xF);
        if (!valid_reg(cpu->rA) || !valid_reg(cpu->rB)) {
            cpu->stat = INS;
            return;
        }

        int regs_ok = 1;
        switch (cpu->icode) {
        case I_IRMOVQ:
            regs_ok = cpu->rA == RNONE && cpu->rB != RNONE;
            break;
        case I_PUSHQ:
        case I_POPQ:
            regs_ok = cpu->rA != RNONE && cpu->rB == RNONE;
            break;
        case I_RRMOVQ:
        case I_RMMOVQ:
        case I_MRMOVQ:
        case I_ALU:
            regs_ok = cpu->rA != RNONE && cpu->rB != RNONE;
            break;
        default:
            break;
        }
        if (!regs_ok) {
            cpu->stat = INS;
            return;
        }
        length++;
    }

    if (needs_valC(cpu->icode)) {
        cpu->valC = read_mem(cpu, cpu->pc + length, 8);
        if (cpu->stat != AOK) return;
        length += 8;
    } else {
        cpu->valC = 0;
    }
    cpu->valP = cpu->pc + length;

    if (cpu->icode == I_HALT)
        cpu->stat = HLT;
}

void decode(CPU *cpu)
{
    int srcA = RNONE;
    int srcB = RNONE;

    switch (cpu->icode) {
    case I_RRMOVQ:
    case I_RMMOVQ:
    case I_ALU:
    case I_PUSHQ:
        srcA = cpu->rA;
        break;
    case I_POPQ:
    case I_RET:
        srcA = RSP;
        break;
    default:
        break;
    }

    switch (cpu->icode) {
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_ALU:
        srcB = cpu->rB;
        break;
    case I_PUSHQ:
    case I_POPQ:
    case I_CALL:
    case I_RET:
        srcB = RSP;
        break;
    default:
        break;
    }

    cpu->valA = srcA == RNONE ? 0 : cpu->reg[srcA];
    cpu->valB = srcB == RNONE ? 0 : cpu->reg[srcB];
}

void execute(CPU *cpu)
{
    uint64_t aluA = 0;
    uint64_t aluB = 0;
    int alufun = 0;

    switch (cpu->icode) {
    case I_RRMOVQ:
    case I_ALU:
        aluA = cpu->valA;
        break;
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
        aluA = cpu->valC;
        break;
    case I_CALL:
    case I_PUSHQ:
        aluA = (uint64_t)-8;
        break;
    case I_RET:
    case I_POPQ:
        aluA = 8;
        break;
    default:
        break;
    }

    switch (cpu->icode) {
    case I_RRMOVQ:
    case I_IRMOVQ:
        aluB = 0;
        break;
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_ALU:
    case I_CALL:
    case I_PUSHQ:
    case I_RET:
    case I_POPQ:
        aluB = cpu->valB;
        break;
    default:
        break;
    }

    if (cpu->icode == I_ALU)
        alufun = cpu->ifun;

    switch (alufun) {
    case 0: cpu->valE = aluB + aluA; break;
    case 1: cpu->valE = aluB - aluA; break;
    case 2: cpu->valE = aluB & aluA; break;
    case 3: cpu->valE = aluB ^ aluA; break;
    default: cpu->valE = aluB + aluA; break;
    }

    cpu->cnd = 0;
    if (cpu->icode == I_RRMOVQ || cpu->icode == I_JMP)
        cpu->cnd = check_cond(cpu, cpu->ifun);

    if (cpu->icode == I_ALU) {
        uint64_t signA = aluA >> 63;
        uint64_t signB = aluB >> 63;
        uint64_t signE = cpu->valE >> 63;
        cpu->zf = cpu->valE == 0;
        cpu->sf = (int)signE;
        if (cpu->ifun == 0)
            cpu->of = (signA == signB) && (signE != signA);
        else if (cpu->ifun == 1)
            cpu->of = (signB != signA) && (signE != signB);
        else
            cpu->of = 0;
    }
}

void memory_stage(CPU *cpu)
{
    cpu->valM = 0;

    switch (cpu->icode) {
    case I_RMMOVQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_MRMOVQ:
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;
    case I_PUSHQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_POPQ:
    case I_RET:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    case I_CALL:
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;
    default:
        break;
    }
}

void write_back(CPU *cpu)
{
    int dstE = RNONE;
    int dstM = RNONE;

    switch (cpu->icode) {
    case I_RRMOVQ:
        if (cpu->cnd) dstE = cpu->rB;
        break;
    case I_IRMOVQ:
    case I_ALU:
        dstE = cpu->rB;
        break;
    case I_PUSHQ:
    case I_POPQ:
    case I_CALL:
    case I_RET:
        dstE = RSP;
        break;
    default:
        break;
    }

    if (cpu->icode == I_MRMOVQ || cpu->icode == I_POPQ)
        dstM = cpu->rA;

    if (dstE != RNONE) cpu->reg[dstE] = cpu->valE;
    if (dstM != RNONE) cpu->reg[dstM] = cpu->valM;
}

void update_pc(CPU *cpu)
{
    if (cpu->icode == I_CALL) {
        cpu->pc = cpu->valC;
    } else if (cpu->icode == I_JMP && cpu->cnd) {
        cpu->pc = cpu->valC;
    } else if (cpu->icode == I_RET) {
        cpu->pc = cpu->valM;
    } else {
        cpu->pc = cpu->valP;
    }
}
