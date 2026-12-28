// What programs can find out about processes. Shared by the kernel and the programs.
#pragma once

enum process_state {
    PROCESS_UNUSED,  // this slot in the table is free
    PROCESS_RUNNING, // running, or waiting for its turn
    PROCESS_WAITING, // all of its threads are waiting for something to happen
    PROCESS_ENDED,   // over, but its parent hasn't asked for the result yet
};

#define PROCESS_NAME_SIZE 16

struct process_info {
    int pid;
    int parent;
    int group;
    int threads;
    enum process_state state;
    char name[PROCESS_NAME_SIZE];
};
