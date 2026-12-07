#include <complex.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef struct {
    double complex alpha; // Amplitude for |0>
    double complex beta;  // Amplitude for |1>
} Qubit;

// Initialize qubit to |0>
Qubit init_zero(void) {
    Qubit q = { 1.0 + 0.0 * I, 0.0 + 0.0 * I };
    return q;
}

// Apply 2x2 unitary gate to qubit state [alpha, beta]^T
Qubit apply_gate(Qubit q, double complex g00, double complex g01,
                         double complex g10, double complex g11) {
    Qubit next;
    next.alpha = g00 * q.alpha + g01 * q.beta;
    next.beta  = g10 * q.alpha + g11 * q.beta;
    return next;
}

// Hadamard gate: creates equal superposition (|0> + |1>) / sqrt(2)
Qubit hadamard(Qubit q) {
    double s = 1.0 / sqrt(2.0);
    return apply_gate(q, s, s, s, -s);
}

// Pauli-X gate: quantum bit-flip (|0> <-> |1>)
Qubit pauli_x(Qubit q) {
    return apply_gate(q, 0.0, 1.0, 1.0, 0.0);
}

// Measure qubit and collapse state to |0> or |1>
int measure(Qubit *q) {
    double p0 = pow(cabs(q->alpha), 2.0);
    double r = (double)rand() / (double)RAND_MAX;

    if (r < p0) {
        q->alpha = 1.0 + 0.0 * I;
        q->beta  = 0.0 + 0.0 * I;
        return 0;
    } else {
        q->alpha = 0.0 + 0.0 * I;
        q->beta  = 1.0 + 0.0 * I;
        return 1;
    }
}

void print_state(const char *label, Qubit q) {
    double p0 = pow(cabs(q.alpha), 2.0);
    double p1 = pow(cabs(q.beta), 2.0);
    printf("%-22s -> P(|0>)=%.2f, P(|1>)=%.2f\n", label, p0, p1);
}

int main(void) {
    srand((unsigned int)time(NULL));

    Qubit q = init_zero();
    print_state("Initial |0>", q);

    q = hadamard(q);
    print_state("After Hadamard", q);

    // Measure 10,000 shots from a fresh Hadamard state to see ~50/50 split
    int zeros = 0, ones = 0;
    for (int i = 0; i < 10000; i++) {
        Qubit sample = hadamard(init_zero());
        if (measure(&sample) == 0) zeros++;
        else ones++;
    }
    printf("10,000 shots on H|0> -> |0>: %d, |1>: %d\n", zeros, ones);

    // Apply Pauli-X after Hadamard and measure once
    q = pauli_x(q);
    print_state("After X gate", q);
    int result = measure(&q);
    printf("Single measurement outcome: |%d>\n", result);

    return 0;
}
