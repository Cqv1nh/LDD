#include "sbtest.h"

#include <signal.h>
#include <sys/utsname.h>
#include <sys/wait.h>

int stress_secs = 80;

static const struct {
	const char *id, *what;
	int (*fn)(void);			/* Con trỏ hàm */
	const char *params;       	/* module parameters for this test */
	int limit;                	/* Giới hạn thời gian của từng test*/
} tests[] = {
	{ "Test 01", "Kiểm tra 2 node device có tồn tại và có số major và minor đúng",									t01, "", 10 },
	{ "Test 02", "Kiểm tra 2 thiết bị không chung buffer, viết vào sbpipe0 và kiểm tra sbpipe1 có trống hay không",	t02, "", 10 },
	{ "Test 03", "Kiểm tra kích thước buffer",                														t03, "capacity=128", 10 },
	{ "Test 04", "Kiểm tra lseek có bị cấm hay không",                   											t04, "", 10 },
	{ "Test 05", "(R1) - Kiểm tra mỗi byte ghi có được đọc đúng một lần hay không",  								t05, "", 10 },
	{ "Test 06", "(R2) - Buffer rỗng, vẫn còn tiến trình ghi đang mở thiết bị. Ngủ đến khi có dữ liệu",       		t06, "", 10 },
	{ "Test 07", "(R3) - Buffer rỗng, không còn tiến trình ghi nào mở thì trả về 0",     							t07, "", 10 },
	{ "Test 08", "(R4) - Lưu nhiều byte nhất có thể và trả về số byte đã lưu",            							t08, "", 10 },
	{ "Test 09", "(R5) - Ngủ khi tiến trình đọc giải phóng chỗ",       												t09, "", 10 },
	{ "Test 10", "(R6) - Lưu tối đa 64 byte và lưu 1 lần, không xen kẽ",  											t10, "", 10 },
	{ "Test 11", "(R7) - Với cờ O_NONBLOCK: trả EAGAIN thay vì ngủ",              									t11, "", 10 },
	{ "Test 12", "(R8) - Đang ngủ thì nhận tín hiệu (signal), trả về ERESTARTSYS",     								t12, "", 10 },
	{ "Test 13", "(R9) - Con trỏ user không hợp lệ thì trả về -EFAULT",             								t13, "", 10 },
	{ "Test 14", "(R10) - poll báo đọc được khi có dữ liệu, ghi được khi còn chỗ trống",							t14, "", 10 },
	{ "Test 15", "(R11) - rmmod bị từ chối khi còn file đang mở",          											t15, "", 10 },
	{ "Test 16", "Test ",     t16, "", 0 },
};

#define NTESTS (int)(sizeof(tests) / sizeof(tests[0]))

/* Chạy 1 hàm test trong 1 tiến trình con.*/
static int run_in_child(int (*fn)(void), int limit)
{
	int status;
	pid_t pid;

	fflush(stdout);				/* Làm trống bộ đệm trước khi tạo chương trình con */
	pid = fork();
	if (pid == 0) {
		alarm(limit);         	/* Nhờ kernel gửi tín hiệu SIGALRM sau thời gian giới hạn để tắt chương trình */
		int rc = fn();			/* Chạy hàm test */
		fflush(stdout);			/* Làm trống bộ đệm trước khi thoát */
		_exit(rc);				
	}
	waitpid(pid, &status, 0);
	if (WIFEXITED(status))							/* WIFEXITED(status) trả về TRUE nếu tiến trình con hoàn thành */
		return WEXITSTATUS(status) ? 1 : 0;			/* WEXITSTATUS(status) mã tiến trình con trả về */
	if (WTERMSIG(status) == SIGALRM)				/* SIGALRM tương đương với alarm() báo thời gian giới hạn đã hết */
		printf("  hung: no result after %d s\n", limit);
	else
		printf("  crashed: %s\n", strsignal(WTERMSIG(status)));
	return 2;
}

int main(int argc, char **argv)
{
	const char *ko = argc > 1 ? argv[1] : "../sbpipe.ko";
	int passed = 0, result[NTESTS];
	struct utsname un;

	if (argc > 2)
		stress_secs = atoi(argv[2]);
	if (geteuid() != 0) {			/* Thoát chương trình với mã 2 nếu không có quyền root */
		printf("Run as root: sudo %s\n", argv[0]);
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);		/* Đẩy ra stdout ngay khi có ký hiệu xuống dòng '\n'*/
	uname(&un); 							/* Lấy thông tin hệ thống */
	printf("Testing %s, kernel %s, %ld CPUs, stress %d s\n", ko, un.release,
	       sysconf(_SC_NPROCESSORS_ONLN), stress_secs);

	for (int i = 0; i < NTESTS; i++) {
		int limit = tests[i].limit ? tests[i].limit : stress_secs + 60;

		printf("\n%s  %s\n", tests[i].id, tests[i].what);
		if (load_module(ko, tests[i].params) != 0) {
			printf("  could not load the module\n");
			result[i] = 1;
			continue;
		}
		int mark = dmesg_lines();
		result[i] = run_in_child(tests[i].fn, limit);
		if (dmesg_problems_since(mark) > 0)
			result[i] = 1;
		if (result[i] == 0)
			passed++;
		printf("  => %s\n", result[i] == 0 ? "PASS" : "FAIL");
	}
	unload_module();

	printf("\n===== SUMMARY =====\n");
	for (int i = 0; i < NTESTS; i++)
		printf("%s  %s  %s\n", tests[i].id, result[i] == 0 ? "PASS" : "FAIL", tests[i].what);
	printf("%d of %d passed\n", passed, NTESTS);
	return passed == NTESTS ? 0 : 1;
}
