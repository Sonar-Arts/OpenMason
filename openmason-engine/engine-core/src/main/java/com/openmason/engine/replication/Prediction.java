package com.openmason.engine.replication;

import com.openmason.engine.abi.ReplicationAbi;

import java.lang.foreign.MemorySegment;

import static com.openmason.engine.replication.MasonReplication.check;

/**
 * Reconciles what a client simulates itself with the server ({@code mrp_predict_*}, OpenMason #135). Every command the
 * client carries out is numbered and kept with the state it led to; the server answers a number with the true state. If
 * that is what was predicted, nothing happens. If not, the client goes back to it and carries out again whatever the
 * server had not seen yet. What a state and a command are, and how one is carried out, is the host's. One thread at a time.
 */
public final class Prediction {

    /** The host's simulation. The arrays are reused: copy what is kept. */
    public interface Model {
        /** Go back to the server's state. */
        void rewind(double[] state);

        /**
         * Carry a command out again.
         *
         * @param predicted the state it led to the first time
         * @param state     in: the state before it; out: the state after it
         */
        void replay(double[] command, double[] predicted, double[] state);
    }

    public enum Answer {
        /** Already answered, or from before a {@link #reset}. */
        OLD,
        /** Predicted right. */
        MATCH,
        /** The model went back and replayed. */
        REWOUND
    }

    private final MemorySegment predict;
    private final double[] command, predicted, state;
    private final MemorySegment commandSegment, predictedSegment, stateSegment;

    /**
     * @param capacity  commands kept; the oldest are forgotten first
     * @param stateAxes numbers in a state, 1..16
     * @param commandAxes numbers in a command, 0..16
     * @param tolerance two states are the same when no number differs by more
     */
    public Prediction(int capacity, int stateAxes, int commandAxes, double tolerance) {
        MasonReplication.require();
        predict = MasonReplication.created(ReplicationAbi.mrp_predict_create(capacity,
            stateAxes, commandAxes, tolerance));
        MasonReplication.CLEANER.register(this,
            new MasonReplication.Destroy(ReplicationAbi::mrp_predict_destroy, predict));
        command = new double[commandAxes];
        predicted = new double[stateAxes];
        state = new double[stateAxes];
        commandSegment = MemorySegment.ofArray(command);
        predictedSegment = MemorySegment.ofArray(predicted);
        stateSegment = MemorySegment.ofArray(state);
    }

    /** A command was carried out here and led to {@code after}. Returns its number (1, 2, ...), to send along. */
    public synchronized int predicted(double[] command, double[] after) {
        System.arraycopy(command, 0, this.command, 0, this.command.length);
        System.arraycopy(after, 0, state, 0, state.length);
        return check(ReplicationAbi.mrp_predict_push(predict, commandSegment, stateSegment));
    }

    /** The server's state after command {@code number}. */
    public synchronized Answer answered(int number, double[] truth, Model model) {
        System.arraycopy(truth, 0, state, 0, state.length);
        Answer answer = switch (check(ReplicationAbi.mrp_predict_ack(predict, number, stateSegment))) {
            case 0 -> Answer.OLD;
            case 1 -> Answer.MATCH;
            default -> Answer.REWOUND;
        };
        if (answer != Answer.REWOUND) return answer;
        model.rewind(state);
        while (check(ReplicationAbi.mrp_predict_replay(predict, commandSegment, predictedSegment)) > 0) {
            model.replay(command, predicted, state);
            check(ReplicationAbi.mrp_predict_replayed(predict, stateSegment));
        }
        return answer;
    }

    /** The state was set, not predicted: answers to earlier commands no longer matter. */
    public synchronized void reset() {
        check(ReplicationAbi.mrp_predict_reset(predict));
    }
}
