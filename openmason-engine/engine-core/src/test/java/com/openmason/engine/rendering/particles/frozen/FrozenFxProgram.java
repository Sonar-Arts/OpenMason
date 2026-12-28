package com.openmason.engine.rendering.particles.frozen;

// The Java simulation as it was when the native one replaced it (OpenMason #200). The reference of ParticleParityTest: never edit.

import com.openmason.engine.rendering.particles.graph.FxStageKind;

import java.util.Arrays;

public final class FrozenFxProgram {

    final FxStageKind stage;
    final int[] uniformCode;
    final int[] laneCode;
    final float[] constants;
    final float[][] curves;
    final int uniformRegisters;
    final int laneRegisters;

    FrozenFxProgram(FxStageKind stage, int[] uniformCode, int[] laneCode, float[] constants, float[][] curves,
              int uniformRegisters, int laneRegisters) {
        this.stage = stage;
        this.uniformCode = uniformCode;
        this.laneCode = laneCode;
        this.constants = constants;
        this.curves = curves;
        this.uniformRegisters = uniformRegisters;
        this.laneRegisters = laneRegisters;
    }

    public FxStageKind stage() { return stage; }

        public int laneInstructions() { return count(laneCode); }

        public int uniformInstructions() { return count(uniformCode); }

    public int laneRegisters() { return laneRegisters; }

    private static int count(int[] code) {
        int n = 0;
        for (int pc = 0; pc < code.length; pc += FrozenFxVm.LENGTH[code[pc]]) {
            n++;
        }
        return n;
    }

        public String disassemble() {
        StringBuilder sb = new StringBuilder();
        sb.append("; ").append(stage).append(" uniform\n");
        listing(sb, uniformCode, "u");
        sb.append("; lanes\n");
        listing(sb, laneCode, "r");
        return sb.toString();
    }

    private void listing(StringBuilder sb, int[] code, String reg) {
        for (int pc = 0; pc < code.length; pc += FrozenFxVm.LENGTH[code[pc]]) {
            int op = code[pc];
            sb.append("  ").append(FrozenFxVm.NAMES[op]);
            for (int k = 1; k < FrozenFxVm.LENGTH[op]; k++) {
                sb.append(k == 1 ? " " : ", ").append(code[pc + k]);
            }
            if (op == FrozenFxVm.CONST) {
                sb.append("  ; ").append(constants[code[pc + 2]]);
            }
            sb.append('\n');
        }
    }

    @Override
    public boolean equals(Object o) {
        return o instanceof FrozenFxProgram p && stage == p.stage && Arrays.equals(uniformCode, p.uniformCode)
                && Arrays.equals(laneCode, p.laneCode) && Arrays.equals(constants, p.constants)
                && Arrays.deepEquals(curves, p.curves) && uniformRegisters == p.uniformRegisters
                && laneRegisters == p.laneRegisters;
    }

    @Override
    public int hashCode() {
        return Arrays.hashCode(laneCode) * 31 + Arrays.hashCode(uniformCode);
    }

    @Override
    public String toString() {
        return "FrozenFxProgram[" + stage + ", " + uniformInstructions() + " uniform + " + laneInstructions()
                + " lane instructions, " + laneRegisters + " registers]";
    }
}
