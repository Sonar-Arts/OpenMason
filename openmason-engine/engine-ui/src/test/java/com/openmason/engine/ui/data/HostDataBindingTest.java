package com.openmason.engine.ui.data;

import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.runtime.Wire;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertInstanceOf;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** What Java adds to the native host data (its rules: ctest {@code ui_host_data}): the handshake, values both ways, exceptions, threads. */
class HostDataBindingTest {

    private static final HostContract CONTRACT = HostContract.of("t:one", 2);
    private static final DataType.Obj ITEM = DataType.object("id", DataType.string(), "n", DataType.integer().orNull());

    private UiHost host; // making one is the handshake

    @BeforeEach
    void open() {
        assumeTrue(MasonPaint.isAvailable(), "the native UI library is not built");
        host = new UiHost();
    }

    private static UiValue item(String id, UiValue n) {
        return new UiValue.Obj(Map.of("id", UiValue.of(id), "n", n));
    }

    @Test
    void valuesCrossBothWays() {
        UiValue value = new UiValue.Obj(Map.of("text", UiValue.of("H\u00e4lfte \ud83c\udf32"), "list",
            new UiValue.Arr(List.of(UiValue.TRUE, UiValue.of(-1.25), UiValue.NULL)), "none", UiValue.Obj.EMPTY));
        DataCell cell = host.data().register("any", new DataCell(DataType.ANY, UiValue.NULL), CONTRACT);
        cell.set(value);
        assertEquals(value, cell.value());
        cell.setState(DataState.LOADING);
        assertEquals(DataState.LOADING, cell.state());
        cell.setState(DataState.failed("why"));
        assertEquals(DataState.failed("why"), cell.state());

        DataCollection list = host.data().register("list", new DataCollection(DataType.list(ITEM, "id")), CONTRACT);
        list.setAll(List.of(item("a", UiValue.of(1)), item("b", UiValue.NULL)));
        list.add(item("c", UiValue.of(3)));
        list.insert(0, item("d", UiValue.of(4)));
        list.update(item("a", UiValue.of(9)));
        list.move(0, 3);
        assertFalse(list.remove("x"));
        list.remove("b");
        assertEquals(List.of(item("a", UiValue.of(9)), item("c", UiValue.of(3)), item("d", UiValue.of(4))), list.items());
        list.post(List.of(UiValue.of(1))); // does not fit: the state fails, the items stay
        host.drain();
        assertInstanceOf(DataState.Failed.class, list.state());
        assertEquals(3, list.items().size());
    }

    @Test
    void refusalsAreTheExceptionsOfJava() {
        DataCell cell = host.data().register("n", new DataCell(DataType.integer(), UiValue.of(1)), CONTRACT);
        assertEquals("data cell of type int: expects int, got string",
            assertThrows(IllegalArgumentException.class, () -> cell.set(UiValue.of("x"))).getMessage());
        assertEquals("data root n is already registered",
            assertThrows(IllegalArgumentException.class, () -> host.data().register("n", cell, CONTRACT)).getMessage());
        assertEquals("post() needs a cell registered with a UiHost", assertThrows(IllegalStateException.class,
            () -> new DataCell(DataType.integer(), UiValue.of(1)).post(UiValue.of(2))).getMessage());
        DataCollection list = new DataCollection(DataType.list(ITEM, "id"));
        assertThrows(IndexOutOfBoundsException.class, () -> list.insert(5, item("a", UiValue.NULL)));
        assertEquals("n: expects int?, got string", ITEM.problem(item("a", UiValue.of("x"))));
    }

    @Test
    void threads() throws InterruptedException {
        DataCell cell = host.data().register("n", new DataCell(DataType.integer(), UiValue.of(0)), CONTRACT);
        StringBuilder order = new StringBuilder();
        assertEquals(0, host.drain());
        IllegalStateException[] refused = {null};
        Thread other = new Thread(() -> {
            host.queue().post(() -> order.append("task ").append(cell.value()));
            cell.post(UiValue.of(1));
            cell.post(UiValue.of(2));
            host.queue().post(() -> order.append(", then ").append(cell.value()));
            host.queue().post(() -> { throw new IllegalStateException("logged"); });
            refused[0] = assertThrows(IllegalStateException.class, () -> cell.set(UiValue.of(3)));
        }, "server");
        other.start();
        other.join();
        assertEquals(UiValue.of(0), cell.value());
        assertEquals(4, host.drain());
        assertEquals("task " + UiValue.of(0) + ", then " + UiValue.of(2), order.toString());
        assertEquals("DataCell.set on thread server; UI data is confined to " + Thread.currentThread().getName()
            + " (post() from other threads)", refused[0].getMessage());

        cell.post(UiValue.of("x")); // a host bug: the producer never hears of it
        host.drain();
        assertInstanceOf(DataState.Failed.class, cell.state());

        host.queue().post(() -> { throw new AssertionError("not swallowed"); });
        assertThrows(AssertionError.class, host::drain);
    }

    @Test
    void describesWhatItOffers() {
        host.data().registerEditable("n", new DataCell(DataType.integer(), UiValue.of(1)), CONTRACT, new EditPolicy("t:one.set", null));
        host.actions().register(new ActionSpec("t:one.set", CONTRACT, 2, DataType.object("value", DataType.integer()), null, null, true), (args, context) -> null);
        host.offer(HostContract.of("t:more", 3));
        host.offerProvider("t:Draw", 1);
        UiValue said = host.describe();
        assertEquals(Wire.object("t:more", UiValue.of(3), "t:one", UiValue.of(2)), Wire.get(said, "hostApis"));
        assertEquals(Wire.object("contract", UiValue.of("t:one"), "type", UiValue.of("int"), "commit", UiValue.of("t:one.set")),
            Wire.get(Wire.get(said, "roots"), "n"));
        assertEquals(Wire.object("contract", UiValue.of("t:one"), "since", UiValue.of(2),
            "params", Wire.object("fields", Wire.object("value", UiValue.of("int")), "nullable", UiValue.FALSE),
            "result", UiValue.of("any"), "reentrancy", UiValue.of("reject"), "cancellable", UiValue.TRUE),
            Wire.get(Wire.get(said, "actions"), "t:one.set"));
        assertEquals(Wire.object("t:Draw", UiValue.of(1)), Wire.get(said, "providers"));
    }
}
