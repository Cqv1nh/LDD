# Hướng Dẫn Biên Dịch và Chạy sbpipe

## Cấu trúc thư mục

```
.
├── sbpipe.c          file c chứa driver
├── Makefile          Makefile biên dịch và xây dựng driver
├── README.md
└── tests/             Thư mục chứa test
    ├── sbtest.h       Chứa shared declarations và macro
    ├── util.c         Các hàm phụ trợ sử dụng trong test
    ├── tests.c        Test 1 đến 15
    ├── stress.c       Test 16 kiểm tra test stress nhiều luồng
    ├── main.c         
    ├── Makefile       Makefile biên dịch các file trong test
    └── run_tests.sh   Biên dịch và chạy các test
```

## Biên dịch driver

```sh
make            # tạo file sbpipe.ko
make clean      # Dọn dẹp các file biên dịch
```

## Nạp và gỡ driver

```sh
sudo insmod sbpipe.ko
sudo insmod sbpipe.ko capacity=8192
ls -l /dev/sbpipe*
sudo rmmod sbpipe
```

## Kiểm tra driver nhanh

```sh
sudo insmod sbpipe.ko
sudo chmod 666 /dev/sbpipe*
echo hello > /dev/sbpipe0 &      
cat /dev/sbpipe0 
sudo rmmod sbpipe
```

## Chạy test

Biên dịch driver trước, sau đó:

```sh
sudo ./tests/run_tests.sh         # Biên dịch bộ test và chạy cả 16 test;
```

`run_tests.sh`có thể chưa cấp quyền thức thi, nếu vậy sử dung lệnh `chmod` để thêm quyền thực thi.

hoặc từng bước:

```sh
cd tests
make                             # tạo ra ./sbtest
sudo ./sbtest                    
```

`sbtest` tự nạp và gỡ nên không cần nạp trước driver. Trước mỗi test chương trình nạp lại driver để mỗi test có buffer trống. Các test bị treo sẽ bị dừng sau thời gian giới hạn và được tính là thất bại, ngoài ra 1 test tính là thất bại nếu `dmesg` hiện ra `BUG`, `WARNING` hoặc `Oops` trong khi chạy. Chương trình in 1 thống kê ở cuối.

Các tùy chọn khác:

```sh
sudo ./sbtest path/to/sbpipe.ko      # Kiểm tra 1 bản biên dịch khác của module
sudo ./sbtest ../sbpipe.ko 10        # stress test chỉ kéo dài 10s
```

Lưu trữ kết quả:

```sh
sudo ./sbtest | tee run.log
sudo dmesg > dmesg.txt
```

## Phát hiện lỗi

`make broken` biên dịch 2 bản driver cố ý tạo lỗi:

| Bản biên dịch | Lỗi của driver| Các test fail do lỗi |
|---|---|---|
| `broken/nolock/sbpipe.ko` | `read()` và `write()` không chiếm lock | T16  |
| `broken/sleeplocked/sbpipe.ko` | luồng đọc và viết ngủ trong khi giữ lock | T06, T09, T16 (bị treo) |

```sh
cd tests
make broken
sudo ./sbtest broken/nolock/sbpipe.ko   
sudo ./sbtest broken/sleeplocked/sbpipe.ko
```