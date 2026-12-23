#include "sbtest.h"
#include <time.h>

/*
	Mở 1 device node. Nếu thất bại, trả về lỗi và thoát chương trình.
*/
int open_dev(const char *path, int flags)
{
	int fd = open(path, flags);

	if (fd < 0) {
		printf("  cannot open %s: %s\n", path, strerror(errno));
		exit(1);
	}
	return fd;
}

/*
	Ngủ trong ms mili giây. 
*/
void msleep(int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	nanosleep(&ts, NULL);
}

/*
	Viết n byte 'a' vào thiết bị, dùng để làm đầy hoặc gần đầy thiết bị.
*/
int fill(int fd, int n)
{
	char buf[CAP];

	memset(buf, 'a', sizeof(buf));
	while (n > 0) {
		ssize_t w = write(fd, buf, n < CAP ? n : CAP);

		if (w <= 0)
			return -1;
		n -= w;
	}
	return 0;
}

/*
	Chạy 1 thread trong nền với 1 lệnh read() hoặc write().
*/
static void *bg_main(void *arg)
{
	struct bg *b = arg;

	if (b->is_write)
		b->ret = write(b->fd, b->buf, b->len);
	else
		b->ret = read(b->fd, b->buf, b->len);
	b->err = errno;
	atomic_store(&b->done, 1);
	return NULL;
}

/*
	Khởi tạo một struct bg và thread rồi chạy hàm bg_main cho thread.
*/
void bg_start(struct bg *b, int fd, int is_write, size_t len)
{
	b->fd = fd;
	b->is_write = is_write;
	b->len = len;
	atomic_store(&b->done, 0);
	pthread_create(&b->thread, NULL, bg_main, b);
}

/*
	Kiểm tra tiến trình nền đã trở về sau mỗi 10ms.
*/
int bg_returned_within(struct bg *b, int ms)
{
	for (int t = 0; t < ms; t += 10) {
		if (atomic_load(&b->done))
			return 1;
		msleep(10);
	}
	return atomic_load(&b->done);
}


/*
	Gỡ module khỏi kernel.
*/
void unload_module(void)
{
	/* Thử đóng lại nhiều lần do module không đóng file ngay lập tức */
	for (int i = 0; i < 30 && access("/sys/module/sbpipe", F_OK) == 0; i++) {
		if (system("rmmod sbpipe 2>/dev/null") == 0)
			break;
		msleep(100);
	}
}

/*
	Nạp module vào kernel. Thử đóng lại module nếu chưa đóng trước khi mở.
*/
int load_module(const char *ko, const char *params)
{
	char cmd[512];

	unload_module();
	snprintf(cmd, sizeof(cmd), "insmod %s %s", ko, params);
	if (system(cmd) != 0)
		return -1;
	for (int i = 0; i < 100; i++) {
		if (access(DEV0, F_OK) == 0 && access(DEV1, F_OK) == 0)
			return 0;
		msleep(20);
	}
	return -1;
}

/*
	Chạy dmesg và đếm số dòng. Dùng để đánh dấu dòng nào tin nhắn của test bắt đầu.
*/
int dmesg_lines(void)
{
	FILE *p = popen("dmesg", "r");
	char line[1024];
	int n = 0;

	while (p && fgets(line, sizeof(line), p))
		n++;
	if (p)
		pclose(p);
	return n;
}

/*
	Chạy dmesg kiểm tra các tin nhắn trong log sau from và đếm các dòng có lỗi hoặc cảnh báo. 
*/
int dmesg_problems_since(int from)
{
	static const char *bad[] = { "BUG:", "WARNING:", "Oops", "Call Trace",
				     "circular locking", "sleeping function called", NULL };
	FILE *p = popen("dmesg", "r");
	char line[1024];
	int n = 0, problems = 0;

	while (p && fgets(line, sizeof(line), p)) {
		if (n++ < from)
			continue;
		for (int i = 0; bad[i]; i++)
			if (strstr(line, bad[i])) {
				printf("  dmesg: %s", line);
				problems++;
				break;
			}
	}
	if (p)
		pclose(p);
	return problems;
}
