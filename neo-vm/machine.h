#ifndef NEO_MACHINE_H
#define NEO_MACHINE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Compiler/backend contract. Value, temporary, floating value, and index are
   abstract roles, not CPU registers. Memory offsets describe VM staging data.
   Code positions and relocation handles are opaque to the compiler. */
typedef enum {
    NEO_MACHINE_ENTER, NEO_MACHINE_RETURN, NEO_MACHINE_FAIL,
    NEO_MACHINE_CONSTANT, NEO_MACHINE_ZERO,
    NEO_MACHINE_LOAD_LOCAL, NEO_MACHINE_STORE_LOCAL, NEO_MACHINE_BINARY_LEFT,
    NEO_MACHINE_LOAD_WORD, NEO_MACHINE_STORE_VALUE, NEO_MACHINE_STORE_WORD,
    NEO_MACHINE_STORE_BYTE, NEO_MACHINE_INCREMENT_WORD,
    NEO_MACHINE_COMPARE, NEO_MACHINE_ADD, NEO_MACHINE_SUBTRACT, NEO_MACHINE_MULTIPLY,
    NEO_MACHINE_DIVIDE, NEO_MACHINE_MODULO,
    NEO_MACHINE_EQUAL_LOCAL, NEO_MACHINE_JUMP, NEO_MACHINE_BRANCH_ZERO,
    NEO_MACHINE_BRANCH_OVERFLOW, NEO_MACHINE_BRANCH_BELOW,
    NEO_MACHINE_COMPARE_WORD, NEO_MACHINE_COMPARE_WORD_CONSTANT,
    NEO_MACHINE_BRANCH_NOT_EQUAL,
    NEO_MACHINE_GUARD_BELOW, NEO_MACHINE_GUARD_EQUAL,
    NEO_MACHINE_COPY, NEO_MACHINE_COPY_INDEXED,
    NEO_MACHINE_INDEX_LOAD, NEO_MACHINE_INDEX_LIMIT, NEO_MACHINE_BRANCH_AT_LEAST,
    NEO_MACHINE_INDEX_STORE_WORD, NEO_MACHINE_INDEX_STORE_VALUE,
    NEO_MACHINE_INDEX_INCREMENT_STORE, NEO_MACHINE_REQUEST_STORE,
    NEO_MACHINE_LOAD_F64, NEO_MACHINE_STORE_F64, NEO_MACHINE_CONSTANT_F64,
    NEO_MACHINE_INT_TO_F64, NEO_MACHINE_F64_TO_INT,
    NEO_MACHINE_STORE_F64_LOCAL, NEO_MACHINE_F64_LEFT, NEO_MACHINE_F64_BINARY,
    NEO_MACHINE_INDEXED_F64, NEO_MACHINE_SEQUENCE_AT,
    NEO_MACHINE_TABLE_BYTE, NEO_MACHINE_TABLE_I32, NEO_MACHINE_TABLE_F64,
    NEO_MACHINE_LOAD_BYTE_INDEXED, NEO_MACHINE_STORE_BYTE_INDEXED,
    NEO_MACHINE_AND_CONSTANT, NEO_MACHINE_SHIFT_LEFT, NEO_MACHINE_BRANCH_NONZERO,
    NEO_MACHINE_LOAD_WORD_INDEXED, NEO_MACHINE_STORE_WORD_INDEXED,
    NEO_MACHINE_CALL, NEO_MACHINE_SUB_ENTER, NEO_MACHINE_SUB_RETURN,
    NEO_MACHINE_GUARD_F64, NEO_MACHINE_COMPARE_F64,
    NEO_MACHINE_SAVE_ACTIVATION, NEO_MACHINE_RESTORE_ACTIVATION
} neo_machine_operation;
typedef enum { NEO_COMPARE_EQUAL=1, NEO_COMPARE_LESS, NEO_COMPARE_GREATER } neo_machine_comparison;
typedef enum { NEO_FLOAT_ADD=1, NEO_FLOAT_SUBTRACT, NEO_FLOAT_MULTIPLY, NEO_FLOAT_DIVIDE } neo_machine_float;
typedef struct {
    unsigned char *bytes;
    size_t capacity, length, branch, address;
} neo_machine_code;

/* Rejected instructions leave length and relocation handles unchanged.
   Arguments are unsigned bit patterns; instruction operands are at most 32 bits
   except CONSTANT_F64. The selected CPU component implements these functions. */
bool neo_machine_emit(neo_machine_code *, neo_machine_operation, const uint64_t *, size_t);
bool neo_machine_patch(neo_machine_code *, size_t relocation, size_t target);
bool neo_machine_data(neo_machine_code *, const unsigned char *, size_t);
bool neo_machine_word(neo_machine_code *, uint32_t);
#endif
