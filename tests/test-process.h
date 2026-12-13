//what the tests ask of their own process and the ones they start, on Linux and FreeBSD alike
#pragma once

#include <fcntl.h>
#include <signal.h>
#ifdef __FreeBSD__
#include <sys/procctl.h>
#include <sys/wait.h>
#else
#include <sys/prctl.h>
#endif

//for the child's side of a spawn: the kernel sends it the signal when the test is gone, even one that was
//killed or failed an assertion
static inline void
test_die_with_parent(int signal_number)
{
#ifdef __FreeBSD__
  procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &signal_number);
#else
  prctl(PR_SET_PDEATHSIG, signal_number);
#endif
}

//how many files the test has open. asks for each number rather than listing /proc/self/fd, which FreeBSD doesn't
//have. a new file gets the lowest free number, so a leak shows up long before the last one asked for, and going
//up to the limit on open files instead could mean a billion
static inline int
test_count_open_files(void)
{
  int count = 0;

  for (int fd = 0; fd < 4096; fd++)
    count += fcntl(fd, F_GETFD) != -1;
  return count;
}
