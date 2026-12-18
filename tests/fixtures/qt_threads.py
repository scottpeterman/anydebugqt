# A PySide6 app with a worker on each of Qt's three threading models, all
# calling work(), and a heartbeat on the main loop. Used to check that Stop
# ends a Qt app cleanly, paused in a worker or running. Line 11 is the
# breakpoint inside work().
import sys
import time

def work(n):
    total = 0
    for i in range(100000):
        total += i * n
        time.sleep(0.05)
    return total

def main():
    from PySide6.QtCore import QObject, QRunnable, QThread, QThreadPool, QTimer, Signal, Slot
    from PySide6.QtWidgets import QApplication, QLabel

    class Worker(QObject):
        done = Signal(int)

        @Slot()
        def run(self):
            self.done.emit(work(1))

    class Thread(QThread):
        def run(self):
            work(2)

    class Runnable(QRunnable):
        def run(self):
            work(3)

    app = QApplication(sys.argv)
    label = QLabel("qt_threads")
    label.show()
    beat = QTimer()
    beat.timeout.connect(lambda: None)
    beat.start(250)
    th = QThread()
    w = Worker()
    w.moveToThread(th)
    th.started.connect(w.run)
    th.start()
    t2 = Thread()
    t2.start()
    QThreadPool.globalInstance().start(Runnable())
    print("qt_threads up", flush=True)
    return app.exec()

if __name__ == "__main__":
    sys.exit(main())
