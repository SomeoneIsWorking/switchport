# The program's threads

`kernel/scheduler.h` runs them on four threads of this machine, one for each emulated core, by priority as the console does.

## Which core

A program names the cores each of its threads may use. As on the console, a ready thread waits for one of them, even when another core is
idle. With `GameOptions::free_cores` these cores are only preferred: a thread that finds them busy goes to an idle one, or takes the place of
a less urgent thread.

- Threads that never ran at the same moment on the console then can. A program that relies on that breaks; so it is an option, for titles
  whose threads never ask which core they are on.
- `svcGetCurrentProcessorNumber` tells a thread away from its cores the first of them.
- `Scheduler::set_free_cores` changes it while the program runs, so both ways can be compared at the same spot of one run.

Spare cores beside the four, which the program does not know of, brought nothing more in Sparks of Hope.

## Looking inside

`Timeline::describe` has a line for each turn of a thread: when it was ready, began and ended, why it stopped, and which thread made it ready.
