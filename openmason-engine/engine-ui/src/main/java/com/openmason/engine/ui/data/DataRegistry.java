package com.openmason.engine.ui.data;

import java.util.HashMap;
import java.util.Map;
import java.util.Objects;

/** The data roots of a host (#289). Documents can only reach what is registered here. */
public final class DataRegistry {

    private final Map<String, DataRoot> roots = new HashMap<>();
    private final UiHost host;

    DataRegistry(UiHost host) {
        this.host = host;
    }

    /** @throws IllegalArgumentException when the name is taken or no identifier */
    public <S extends DataSource> S register(String root, S source, HostContract contract) {
        add(new DataRoot(root, source, contract, null));
        return source;
    }

    /** A root two-way bindings may edit through drafts that {@code policy}'s action applies. */
    public DataCell registerEditable(String root, DataCell cell, HostContract contract, EditPolicy policy) {
        add(new DataRoot(root, cell, contract, Objects.requireNonNull(policy, "policy")));
        return cell;
    }

    private void add(DataRoot r) {
        host.call("root", UiValue.of(r.name()), r.source().address(), UiValue.of(r.contract().id()),
            UiValue.of(r.contract().version()), r.edit() == null ? UiValue.NULL : UiValue.of(r.edit().commitAction()));
        r.source().attach(host);
        roots.put(r.name(), r);
    }

    /** @return the root, or {@code null} when the host has none by that name */
    public DataRoot root(String name) {
        return roots.get(name);
    }
}
