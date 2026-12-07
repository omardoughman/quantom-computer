#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Conceptual memory map constants (simplified educational model) */
#define RAM_SIZE        (16 * 1024)       /* 16 KB toy RAM for demonstration */
#define MMIO_GPU_STATUS 0x3F00u           /* Fake GPU status register */
#define MMIO_UART_OUT   0x3F04u           /* Fake debug/console output register */

/* Toy instruction opcodes for a tiny virtual loop */
enum {
    OP_NOP   = 0x00,
    OP_WR_IO = 0x01, /* Write immediate byte to MMIO_UART_OUT */
    OP_RD_IO = 0x02, /* Read MMIO_GPU_STATUS into register A */
    OP_HALT  = 0xFF
};

typedef struct {
    uint8_t  *ram;
    size_t    ram_size;
    uint64_t  rip;          /* Instruction pointer */
    uint8_t   reg_a;        /* General-purpose toy accumulator */
    uint32_t  gpu_status;   /* Simulated GPU status flags */
    bool      halted;
} PS5Context;

static void ps5_init(PS5Context *ctx, size_t ram_size) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->ram_size = ram_size;
    ctx->ram = (uint8_t *)calloc(1, ram_size);
    if (!ctx->ram) {
        fprintf(stderr, "Out of memory allocating virtual RAM\n");
        exit(EXIT_FAILURE);
    }
    ctx->gpu_status = 0x00000001u; /* Pretend GPU is ready */
}

static void ps5_free(PS5Context *ctx) {
    free(ctx->ram);
    ctx->ram = NULL;
}

static uint8_t mmio_read8(PS5Context *ctx, uint32_t addr) {
    if (addr == MMIO_GPU_STATUS) {
        return (uint8_t)(ctx->gpu_status & 0xFFu);
    }
    return 0x00;
}

static void mmio_write8(PS5Context *ctx, uint32_t addr, uint8_t val) {
    if (addr == MMIO_UART_OUT) {
        putchar((int)val);
        fflush(stdout);
    } else if (addr == MMIO_GPU_STATUS) {
        ctx->gpu_status = val;
    }
}

static uint8_t mem_read8(PS5Context *ctx, uint32_t addr) {
    if (addr >= MMIO_GPU_STATUS && addr < MMIO_GPU_STATUS + 0x100u) {
        return mmio_read8(ctx, addr);
    }
    if (addr < ctx->ram_size) {
        return ctx->ram[addr];
    }
    fprintf(stderr, "Bus fault on read at 0x%08X\n", addr);
    ctx->halted = true;
    return 0xFF;
}

static void mem_write8(PS5Context *ctx, uint32_t addr, uint8_t val) {
    if (addr >= MMIO_GPU_STATUS && addr < MMIO_GPU_STATUS + 0x100u) {
        mmio_write8(ctx, addr, val);
        return;
    }
    if (addr < ctx->ram_size) {
        ctx->ram[addr] = val;
        return;
    }
    fprintf(stderr, "Bus fault on write at 0x%08X\n", addr);
    ctx->halted = true;
}

static void ps5_step(PS5Context *ctx) {
    if (ctx->halted || ctx->rip >= ctx->ram_size) {
        ctx->halted = true;
        return;
    }

    uint8_t opcode = mem_read8(ctx, (uint32_t)ctx->rip++);
    switch (opcode) {
        case OP_NOP:
            break;
        case OP_WR_IO: {
            uint8_t ch = mem_read8(ctx, (uint32_t)ctx->rip++);
            mem_write8(ctx, MMIO_UART_OUT, ch);
            break;
        }
        case OP_RD_IO:
            ctx->reg_a = mem_read8(ctx, MMIO_GPU_STATUS);
            break;
        case OP_HALT:
            ctx->halted = true;
            break;
        default:
            fprintf(stderr, "Unknown opcode 0x%02X at RIP=0x%llX\n",
                    opcode, (unsigned long long)(ctx->rip - 1));
            ctx->halted = true;
            break;
    }
}

static void load_demo_program(PS5Context *ctx) {
    const char *msg = "PS5 skeleton alive\n";
    size_t idx = 0;

    for (size_t i = 0; msg[i] != '\0'; i++) {
        ctx->ram[idx++] = OP_WR_IO;
        ctx->ram[idx++] = (uint8_t)msg[i];
    }
    ctx->ram[idx++] = OP_RD_IO;
    ctx->ram[idx++] = OP_HALT;
}

int main(void) {
    PS5Context ctx;
    ps5_init(&ctx, RAM_SIZE);
    load_demo_program(&ctx);

    while (!ctx.halted) {
        ps5_step(&ctx);
    }

    printf("Halted. reg_a=0x%02X, gpu_status=0x%08X\n", ctx.reg_a, ctx.gpu_status);
    ps5_free(&ctx);
    return 0;
}
