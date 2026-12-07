#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM_SIZE        (64 * 1024)       /* 64 KB virtual RAM */
#define STACK_TOP       (RAM_SIZE - 4)    /* Top of downward-growing stack */
#define MMIO_BASE       0x0000F000u
#define MMIO_GPU_STATUS (MMIO_BASE + 0x00u)
#define MMIO_GPU_FRAME  (MMIO_BASE + 0x04u)
#define MMIO_UART_OUT   (MMIO_BASE + 0x08u)
#define MMIO_IRQ_FLAGS  (MMIO_BASE + 0x0Cu)

/* Expanded instruction set for the skeleton VM */
enum {
    OP_NOP      = 0x00,
    OP_HALT     = 0x01,
    OP_LDI_A    = 0x02, /* reg_a = imm8 */
    OP_LDI_B    = 0x03, /* reg_b = imm8 */
    OP_ADD_AB   = 0x04, /* reg_a = reg_a + reg_b */
    OP_SUB_AB   = 0x05, /* reg_a = reg_a - reg_b */
    OP_INC_A    = 0x06, /* reg_a++ */
    OP_DEC_A    = 0x07, /* reg_a-- */
    OP_CMP_AB   = 0x08, /* set zero/carry flags from reg_a - reg_b */
    OP_JMP      = 0x09, /* pc = imm16 */
    OP_JZ       = 0x0A, /* if zero_flag: pc = imm16 */
    OP_JNZ      = 0x0B, /* if !zero_flag: pc = imm16 */
    OP_PUSH_A   = 0x0C, /* push reg_a onto stack */
    OP_POP_A    = 0x0D, /* pop top of stack into reg_a */
    OP_CALL     = 0x0E, /* push return pc (16-bit), jump to imm16 */
    OP_RET      = 0x0F, /* pop 16-bit return pc and jump */
    OP_LD_MEM_A = 0x10, /* reg_a = read8(imm16) */
    OP_ST_MEM_A = 0x11, /* write8(imm16, reg_a) */
    OP_PUTC_A   = 0x12, /* write reg_a to MMIO_UART_OUT */
    OP_FRAME_PP = 0x13, /* increment simulated GPU frame counter */
    OP_POP_B    = 0x14  /* pop top of stack into reg_b */
};

typedef struct {
    uint8_t  *ram;
    size_t    ram_size;
    uint16_t  pc;         /* Program counter */
    uint16_t  sp;         /* Stack pointer */
    uint8_t   reg_a;      /* Accumulator */
    uint8_t   reg_b;      /* Secondary register */
    bool      zf;         /* Zero flag */
    bool      cf;         /* Carry / borrow flag */
    uint32_t  gpu_status;
    uint32_t  frame_count;
    uint32_t  irq_flags;
    uint64_t  cycles;
    bool      halted;
} PS5Vm;

static bool vm_init(PS5Vm *vm, size_t ram_size) {
    memset(vm, 0, sizeof(*vm));
    if (ram_size < 0x100u) {
        return false;
    }
    vm->ram_size = ram_size;
    vm->ram = (uint8_t *)calloc(1, ram_size);
    if (!vm->ram) {
        return false;
    }
    vm->sp = (uint16_t)STACK_TOP;
    vm->gpu_status = 0x00000001u; /* GPU ready bit */
    return true;
}

static void vm_free(PS5Vm *vm) {
    free(vm->ram);
    vm->ram = NULL;
}

static uint8_t mmio_read8(PS5Vm *vm, uint16_t addr) {
    switch (addr) {
        case MMIO_GPU_STATUS:
            return (uint8_t)(vm->gpu_status & 0xFFu);
        case MMIO_GPU_FRAME:
            return (uint8_t)(vm->frame_count & 0xFFu);
        case MMIO_IRQ_FLAGS:
            return (uint8_t)(vm->irq_flags & 0xFFu);
        default:
            return 0x00u;
    }
}

static void mmio_write8(PS5Vm *vm, uint16_t addr, uint8_t val) {
    switch (addr) {
        case MMIO_UART_OUT:
            putchar((int)val);
            fflush(stdout);
            break;
        case MMIO_GPU_STATUS:
            vm->gpu_status = val;
            break;
        case MMIO_IRQ_FLAGS:
            /* Writing clears acknowledged IRQ bits */
            vm->irq_flags &= ~(uint32_t)val;
            break;
        default:
            break;
    }
}

static uint8_t mem_read8(PS5Vm *vm, uint16_t addr) {
    if (addr >= MMIO_BASE && addr < MMIO_BASE + 0x40u) {
        return mmio_read8(vm, addr);
    }
    if ((size_t)addr < vm->ram_size) {
        return vm->ram[addr];
    }
    fprintf(stderr, "\n[FAULT] Read out of bounds at 0x%04X\n", addr);
    vm->halted = true;
    return 0xFFu;
}

static void mem_write8(PS5Vm *vm, uint16_t addr, uint8_t val) {
    if (addr >= MMIO_BASE && addr < MMIO_BASE + 0x40u) {
        mmio_write8(vm, addr, val);
        return;
    }
    if ((size_t)addr < vm->ram_size) {
        vm->ram[addr] = val;
        return;
    }
    fprintf(stderr, "\n[FAULT] Write out of bounds at 0x%04X\n", addr);
    vm->halted = true;
}

static uint8_t fetch8(PS5Vm *vm) {
    uint8_t v = mem_read8(vm, vm->pc);
    vm->pc++;
    return v;
}

static uint16_t fetch16(PS5Vm *vm) {
    uint16_t lo = fetch8(vm);
    uint16_t hi = fetch8(vm);
    return (uint16_t)(lo | (hi << 8));
}

static void push8(PS5Vm *vm, uint8_t val) {
    if (vm->sp == 0) {
        fprintf(stderr, "\n[FAULT] Stack underflow\n");
        vm->halted = true;
        return;
    }
    mem_write8(vm, vm->sp--, val);
}

static uint8_t pop8(PS5Vm *vm) {
    if ((size_t)vm->sp >= vm->ram_size - 1) {
        fprintf(stderr, "\n[FAULT] Stack overflow\n");
        vm->halted = true;
        return 0x00u;
    }
    return mem_read8(vm, ++vm->sp);
}

static void push16(PS5Vm *vm, uint16_t val) {
    push8(vm, (uint8_t)(val & 0xFFu));
    push8(vm, (uint8_t)((val >> 8) & 0xFFu));
}

static uint16_t pop16(PS5Vm *vm) {
    uint16_t hi = pop8(vm);
    uint16_t lo = pop8(vm);
    return (uint16_t)(lo | (hi << 8));
}

static void vm_step(PS5Vm *vm) {
    if (vm->halted) {
        return;
    }

    uint8_t op = fetch8(vm);
    vm->cycles++;

    switch (op) {
        case OP_NOP:
            break;

        case OP_HALT:
            vm->halted = true;
            break;

        case OP_LDI_A:
            vm->reg_a = fetch8(vm);
            break;

        case OP_LDI_B:
            vm->reg_b = fetch8(vm);
            break;

        case OP_ADD_AB: {
            uint16_t sum = (uint16_t)vm->reg_a + (uint16_t)vm->reg_b;
            vm->reg_a = (uint8_t)sum;
            vm->zf = (vm->reg_a == 0);
            vm->cf = (sum > 0xFFu);
            break;
        }

        case OP_SUB_AB: {
            vm->cf = (vm->reg_a < vm->reg_b);
            vm->reg_a = (uint8_t)(vm->reg_a - vm->reg_b);
            vm->zf = (vm->reg_a == 0);
            break;
        }

        case OP_INC_A:
            vm->reg_a++;
            vm->zf = (vm->reg_a == 0);
            break;

        case OP_DEC_A:
            vm->reg_a--;
            vm->zf = (vm->reg_a == 0);
            break;

        case OP_CMP_AB:
            vm->zf = (vm->reg_a == vm->reg_b);
            vm->cf = (vm->reg_a < vm->reg_b);
            break;

        case OP_JMP:
            vm->pc = fetch16(vm);
            break;

        case OP_JZ: {
            uint16_t target = fetch16(vm);
            if (vm->zf) {
                vm->pc = target;
            }
            break;
        }

        case OP_JNZ: {
            uint16_t target = fetch16(vm);
            if (!vm->zf) {
                vm->pc = target;
            }
            break;
        }

        case OP_PUSH_A:
            push8(vm, vm->reg_a);
            break;

        case OP_POP_A:
            vm->reg_a = pop8(vm);
            break;

        case OP_CALL: {
            uint16_t target = fetch16(vm);
            push16(vm, vm->pc);
            vm->pc = target;
            break;
        }

        case OP_RET:
            vm->pc = pop16(vm);
            break;

        case OP_LD_MEM_A: {
            uint16_t addr = fetch16(vm);
            vm->reg_a = mem_read8(vm, addr);
            break;
        }

        case OP_ST_MEM_A: {
            uint16_t addr = fetch16(vm);
            mem_write8(vm, addr, vm->reg_a);
            break;
        }

        case OP_PUTC_A:
            mem_write8(vm, MMIO_UART_OUT, vm->reg_a);
            break;

        case OP_FRAME_PP:
            vm->frame_count++;
            break;

        case OP_POP_B:
            vm->reg_b = pop8(vm);
            break;

        default:
            fprintf(stderr, "\n[FAULT] Unknown opcode 0x%02X at RIP=0x%04X\n",
                    op, (unsigned int)(vm->pc - 1u));
            vm->halted = true;
            break;
    }
}

static void load_demo_program(PS5Vm *vm) {
    const char *message = "PS5 full emulator alive\n";
    size_t pc = 0;

    for (size_t i = 0; message[i] != '\0'; i++) {
        vm->ram[pc++] = OP_LDI_A;
        vm->ram[pc++] = (uint8_t)(unsigned char)message[i];
        vm->ram[pc++] = OP_PUTC_A;
    }
    vm->ram[pc++] = OP_FRAME_PP;
    vm->ram[pc++] = OP_HALT;
}

int main(void) {
    PS5Vm vm;
    if (!vm_init(&vm, RAM_SIZE)) {
        fprintf(stderr, "Out of memory allocating virtual RAM\n");
        return EXIT_FAILURE;
    }

    load_demo_program(&vm);
    while (!vm.halted && vm.cycles < 1000000u) {
        vm_step(&vm);
    }

    if (vm.cycles >= 1000000u && !vm.halted) {
        fprintf(stderr, "\n[FAULT] Instruction limit exceeded\n");
        vm.halted = true;
    }

    fprintf(stdout, "Halted. reg_a=0x%02X, gpu_status=0x%08X\n",
            vm.reg_a, vm.gpu_status);
    vm_free(&vm);
    return 0;
}