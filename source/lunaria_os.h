#pragma once
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <unistd.h>
#define LUNA_SEND_NOSIGNAL 0
size_t luna_os_stack_remaining(void);
uint64_t luna_os_boottime_ns(void);
uint64_t luna_os_uptime_ns(void);
uintptr_t luna_os_thread_token(void);
ssize_t luna_socket_send(int fd,const void *buf,size_t n,int flags);
static inline void luna_fd_close(int fd) { if (fd >= 0) close(fd); }
