#include <capstone/capstone.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(CS_VERSION_MAJOR == 5 && CS_VERSION_MINOR == 0 && CS_VERSION_EXTRA == 9,
               "fo2lift requires Capstone 5.0.9");

typedef struct {
    int64_t value; /* immediate or memory displacement */
    int32_t scale;
    uint16_t reg;
    uint16_t segment, base, index;
    uint8_t kind, size;
} fo2_operand;

typedef struct {
    fo2_operand operands[8];
    uint32_t address;
    uint8_t size, operand_count;
    uint8_t bytes[15];
    uint8_t mnemonic[32];
    uint8_t op_str[160];
} fo2_instruction;

typedef struct {
    csh handle;
    cs_insn *insn;
} fo2_decoder;

int fo2_cs_open(int detail, fo2_decoder **out)
{
    csh handle;
    cs_err err = cs_open(CS_ARCH_X86, CS_MODE_32, &handle);
    if (err != CS_ERR_OK)
        return err;
    err = cs_option(handle, CS_OPT_SYNTAX, CS_OPT_SYNTAX_INTEL);
    if (err == CS_ERR_OK)
        err = cs_option(handle, CS_OPT_DETAIL, detail ? CS_OPT_ON : CS_OPT_OFF);
    /* Skipdata is off on a new handle. */
    if (err != CS_ERR_OK) {
        cs_close(&handle);
        return err;
    }
    fo2_decoder *decoder = malloc(sizeof(*decoder));
    if (!decoder) {
        cs_close(&handle);
        return CS_ERR_MEM;
    }
    decoder->handle = handle;
    decoder->insn = cs_malloc(handle);
    if (!decoder->insn) {
        cs_close(&handle);
        free(decoder);
        return CS_ERR_MEM;
    }
    *out = decoder;
    return CS_ERR_OK;
}

void fo2_cs_close(fo2_decoder *decoder)
{
    cs_free(decoder->insn, 1);
    cs_close(&decoder->handle);
    free(decoder);
}

/* 0 writes a record; -1 is an undecodable window; -2 is a malformed record. */
int fo2_cs_decode(fo2_decoder *decoder, const uint8_t *bytes, size_t size,
                  uint32_t address, fo2_instruction *out)
{
    uint64_t va = address;
    const size_t available = size;
    cs_insn *insn = decoder->insn;
    if (!cs_disasm_iter(decoder->handle, &bytes, &size, &va, insn)) {
        cs_err err = cs_errno(decoder->handle);
        return err == CS_ERR_OK ? -1 : (int)err;
    }

    if (!insn->size || insn->size > sizeof(out->bytes) || insn->size > available)
        return -2;
    memset(out, 0, sizeof(*out));
    out->address = address;
    out->size = (uint8_t)insn->size;
    memcpy(out->bytes, insn->bytes, insn->size);
    _Static_assert(sizeof(out->mnemonic) == sizeof(insn->mnemonic), "mnemonic size");
    _Static_assert(sizeof(out->op_str) == sizeof(insn->op_str), "operand text size");
    /* Capstone need only initialize its strings through the NUL. */
    strncpy((char *)out->mnemonic, insn->mnemonic, sizeof(out->mnemonic) - 1);
    strncpy((char *)out->op_str, insn->op_str, sizeof(out->op_str) - 1);
    if (!insn->detail)
        return CS_ERR_OK;

    const cs_x86 *x86 = &insn->detail->x86;
    if (x86->op_count > sizeof(out->operands) / sizeof(out->operands[0]))
        return -2;
    out->operand_count = x86->op_count;
    for (size_t i = 0; i < x86->op_count; ++i) {
        const cs_x86_op *op = &x86->operands[i];
        fo2_operand *dst = &out->operands[i];
        dst->size = op->size;
        switch (op->type) {
        case X86_OP_INVALID:
            break;
        case X86_OP_REG:
            dst->kind = 1;
            dst->reg = (uint16_t)op->reg;
            break;
        case X86_OP_IMM:
            dst->kind = 2;
            dst->value = op->imm;
            break;
        case X86_OP_MEM:
            dst->kind = 3;
            dst->segment = (uint16_t)op->mem.segment;
            dst->base = (uint16_t)op->mem.base;
            dst->index = (uint16_t)op->mem.index;
            dst->scale = op->mem.scale;
            dst->value = op->mem.disp;
            break;
        default:
            return -2;
        }
    }
    return CS_ERR_OK;
}

const char *fo2_cs_error(int status)
{
    return cs_strerror((cs_err)status);
}

void fo2_cs_version(int *major, int *minor, int *patch)
{
    cs_version(major, minor);
    *patch = CS_VERSION_EXTRA;
}

const size_t *fo2_cs_layout(size_t *count)
{
    static const size_t layout[] = {
        sizeof(fo2_operand), _Alignof(fo2_operand),
        offsetof(fo2_operand, value), offsetof(fo2_operand, scale),
        offsetof(fo2_operand, reg), offsetof(fo2_operand, segment),
        offsetof(fo2_operand, base), offsetof(fo2_operand, index),
        offsetof(fo2_operand, kind), offsetof(fo2_operand, size),
        sizeof(fo2_instruction), _Alignof(fo2_instruction),
        offsetof(fo2_instruction, operands), offsetof(fo2_instruction, address),
        offsetof(fo2_instruction, size), offsetof(fo2_instruction, operand_count),
        offsetof(fo2_instruction, bytes), offsetof(fo2_instruction, mnemonic),
        offsetof(fo2_instruction, op_str),
    };
    *count = sizeof(layout) / sizeof(layout[0]);
    return layout;
}
