/* Tiny x86-64 Linux program with no libraries. Used to test Box64 on a phone.
   Prints a line and exits with 0. Built static, so it needs no x86 system files. */
static long sys3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "0"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
}
void _start(void) {
    static const char msg[] = "Hello from x86-64 code, running through Box64 on ARM!\n";
    sys3(1, 1, (long)msg, sizeof(msg) - 1);   /* write(1, msg, len) */
    sys3(60, 0, 0, 0);                        /* exit(0) */
}
