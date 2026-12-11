#pragma once

#include <wayland-server-core.h>

#include <functional>

namespace fd {

// A wl_listener calling a C++ function. Must stay at a fixed address while connected (keep it
// inside a heap object), and disconnects itself when destroyed.
struct Listener {
    wl_listener listener{};   // first member: the callback recovers `this` from it
    std::function<void(void*)> fn;

    Listener() = default;
    Listener(Listener const&) = delete;
    Listener& operator=(Listener const&) = delete;
    ~Listener() { disconnect(); }

    void connect(wl_signal* signal, std::function<void(void*)> f) {
        disconnect();
        fn = std::move(f);
        listener.notify = [](wl_listener* l, void* data) { reinterpret_cast<Listener*>(l)->fn(data); };
        wl_signal_add(signal, &listener);
    }
    void disconnect() {
        if (listener.link.next) {
            wl_list_remove(&listener.link);
            listener.link = {};
        }
    }
};

} // namespace fd
