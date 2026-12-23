#ifndef SBTEST_H
#define SBTEST_H

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef DEV0
#define DEV0 "/dev/sbpipe0"
#define DEV1 "/dev/sbpipe1"
#endif
#define CAP  4096                 /* Dung lượng mặc định */

/*
	Macro cho việc kiểm tra điều kiện.
*/
#define CHECK(cond, ...) do {                           \
	if (!(cond)) {                                      \
		printf("  FAIL (line %d): ", __LINE__);         \
		printf(__VA_ARGS__);                            \
		printf("\n");                                   \
		return 1;                                       \
	}                                                   \
} while (0)

extern int stress_secs;


int  open_dev(const char *path, int flags);
void msleep(int ms);
int  fill(int fd, int n);

/* 
	struct bg chứa thread và các thông tin liên quan đến việc đọc/viết đến device.
*/
struct bg {
	pthread_t thread;
	int fd, is_write;
	char buf[128];
	size_t len;
	ssize_t ret;                  /* Giá trị hàm read()/write() trả về */
	int err;                      /* Mã lỗi */
	atomic_int done;              /* Có giá trị bằng 1 khi hoàn thành read()/write() */
};
void bg_start(struct bg *b, int fd, int is_write, size_t len);
int  bg_returned_within(struct bg *b, int ms);

int  load_module(const char *ko, const char *params);
void unload_module(void);
int  dmesg_lines(void);
int  dmesg_problems_since(int line);


int t01(void); int t02(void); int t03(void); int t04(void);
int t05(void); int t06(void); int t07(void); int t08(void);
int t09(void); int t10(void); int t11(void); int t12(void);
int t13(void); int t14(void); int t15(void); int t16(void);

#endif
