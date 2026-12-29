package org.wangshu.ime;

/** Coalesces worker hypotheses into one pending UI delivery per recording. */
final class VoicePreviewDelivery {
    interface Scheduler { void post(Runnable action); }
    interface Listener { void partial(String text); }

    private final Scheduler scheduler;
    private final Listener listener;
    private String pending;
    private boolean scheduled;
    private boolean closed;
    private Thread delivering;

    VoicePreviewDelivery(Scheduler scheduler, Listener listener) {
        this.scheduler = scheduler;
        this.listener = listener;
    }

    void offer(String text) {
        synchronized (this) {
            if (closed) return;
            pending = text;
            if (scheduled) return;
            scheduled = true;
        }
        scheduler.post(this::deliver);
    }

    private void deliver() {
        String text;
        synchronized (this) {
            if (closed) return;
            text = pending;
            pending = null;
            // Keep scheduled set. New hypotheses coalesce while the UI is busy.
            delivering = Thread.currentThread();
        }
        try {
            listener.partial(text);
        } finally {
            boolean again;
            synchronized (this) {
                delivering = null;
                again = !closed && pending != null;
                scheduled = again;
                notifyAll();
            }
            if (again) scheduler.post(this::deliver);
        }
    }

    synchronized void close() {
        closed = true;
        pending = null;
        // Preserve the old close boundary without holding a lock across UI
        // work. A callback may also cancel its own recording reentrantly.
        boolean interrupted = false;
        while (delivering != null && delivering != Thread.currentThread()) {
            try {
                wait();
            } catch (InterruptedException ignored) {
                interrupted = true;
            }
        }
        if (interrupted) Thread.currentThread().interrupt();
    }
}
