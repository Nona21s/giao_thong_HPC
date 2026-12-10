# Giao thông HPC

Mô phỏng giao thông Cellular Automaton 2D tại nút giao bốn hướng, xây dựng bằng C++17, Qt Widgets và OpenMP.

Ứng dụng có giao diện đồ họa, chương trình dòng lệnh, bộ benchmark CSV và bộ kiểm thử.

## Mô hình

- Lưới vuông mặc định **500 x 500 ô**, được lưu thành ma trận 2D. Mỗi xe được chọn ngẫu nhiên đồng đều một trong ba tuyến rẽ trái, đi thẳng hoặc rẽ phải; các tuyến rẽ được biểu diễn bằng đường đi liên tiếp trên ô lưới. Xe chỉ được sinh trên các đoạn đường đi vào giao lộ.
- Xe tuân theo NaSch: tăng tốc tối đa một ô mỗi bước đến `vmax` (mặc định 5), giới hạn tốc độ theo khoảng trống phía trước, sau đó giảm tốc ngẫu nhiên với xác suất `p` (mặc định 0,1). Ô lưới là đơn vị khoảng cách; một bước mô phỏng là một lần cập nhật đồng bộ.
- Đèn có hai pha cố định: Bắc/Nam xanh rồi Đông/Tây xanh. Thời lượng từng pha cấu hình được; chưa có pha vàng hoặc tín hiệu riêng cho xe rẽ. Xe đã vào giao lộ được phép thoát khi pha đổi; các ô xe đi qua trong cùng bước được đặt trước để ngăn các tuyến xung đột chiếm cùng vị trí.
- `arrival_rate` là xác suất sinh xe ở đầu làn mỗi bước khi ô đó trống; `initial_density` là xác suất ban đầu có xe trên các ô của làn đi vào trước giao lộ.
- Hạt giống tạo trạng thái và giảm tốc ngẫu nhiên có tính xác định. Cập nhật tuần tự và OpenMP cho cùng kết quả.
- `average_waiting_time` là số bước dừng trung bình của các xe đã rời lưới; `average_queue_length` là số xe đứng yên trung bình sau mỗi bước.

## Yêu cầu

- Windows 10/11.
- Visual Studio Community với workload **Desktop development with C++** (MSVC).
- CMake 3.21 trở lên; OpenMP đi kèm MSVC.
- Qt 6.2 trở lên, cài riêng qua Qt Online Installer, chọn Qt Widgets và bộ kit MSVC khớp với Visual Studio.
- Python 3 chỉ cần để chạy script benchmark; `matplotlib` chỉ cần để vẽ biểu đồ.

Không tải mã nguồn hoặc dependency bên ngoài tự động. Nếu Qt chưa được cài hoặc CMake chưa tìm thấy Qt, cấu hình sẽ dừng và hướng dẫn đặt đường dẫn kit Qt.

## Build và chạy nhanh

1. Cài Visual Studio, CMake và Qt theo mục Yêu cầu.
2. Mở **Developer PowerShell for VS** tại thư mục dự án, đặt `QT_DIR` tới kit MSVC đã cài rồi build:

   ```powershell
   $env:QT_DIR = "C:\Qt\6.12.0\msvc2022_64"
   .\build_windows.bat
   ```

   Sửa số phiên bản/kit cho khớp máy của bạn. Script cấu hình CMake, build Release và chạy CTest; nếu Qt chưa có, cài Qt trước.
3. Chạy `run_gui.bat`. CMake tự triển khai Qt runtime và plugin cạnh file thực thi sau khi build. Có thể sao chép thư mục `build\Release` cùng thư mục `build\config` để đóng gói bản chạy portable.

Nếu muốn cấu hình/build thủ công:

```powershell
cmake -S . -B build -DCMAKE_PREFIX_PATH="C:\Qt\6.12.0\msvc2022_64"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\traffic_ca_gui.exe
```

Trong Visual Studio, dùng **File → Open → Folder...** để mở thư mục có `CMakeLists.txt`. Chọn target `traffic_ca_gui` làm startup item, sau đó nhấn **Ctrl+F5** để chạy.

## Sử dụng

Trong GUI, chọn kịch bản và chỉnh kích thước lưới (mỗi cạnh 50–500 ô, mặc định 500), số bước, mật độ và xác suất xe đến, seed, `vmax`, xác suất giảm tốc NaSch, thời lượng hai pha đèn và chế độ OpenMP. Khi bật OpenMP, chọn số luồng từ 1 đến 64 (mặc định 4); ô chọn luồng bị khóa khi OpenMP tắt. Xe đến và xe ban đầu tự chọn ngẫu nhiên đồng đều hướng rẽ trái, thẳng hoặc phải. Các nút **Chạy**, **Tạm dừng**, **Bước tiếp** và **Đặt lại** điều khiển mô phỏng. Khi sửa tham số, lần chạy/bước kế tiếp sẽ khởi tạo lại mô phỏng theo cấu hình đang hiển thị.

CLI dùng kịch bản đầu tiên trong `config\scenarios.json` nếu không chỉ định file:

```powershell
.\build\Release\traffic_ca.exe --steps 2000 --seed 123 --grid-size 500 --arrival-rate 0.3 --max-speed 5 --slowdown 0.1 --parallel --threads 8
.\build\Release\traffic_ca.exe --parallel
.\build\Release\traffic_ca.exe --scenario .\config\scenarios.json
```

`--threads N` nhận giá trị 1–64 và cần dùng cùng `--parallel`; nếu không chỉ định số luồng, OpenMP dùng mặc định runtime. `traffic_ca --help` liệt kê các tham số. Kết quả in số xe đã rời lưới, thời gian chờ trung bình, hàng chờ trung bình, xe còn lại và state hash.

## Benchmark

```powershell
.\scripts\run_benchmark.ps1 -AllScenarios
python .\scripts\plot.py .\results\benchmark.csv --view scenario-comparison --grid-size 500 --threads 4
python .\scripts\plot.py .\results\benchmark.csv --view scenario-speedup --grid-size 500 --threads 4
python .\scripts\plot.py .\results\benchmark.csv --view thread-scaling --scenario "Giờ cao điểm" --grid-size 500
python .\scripts\plot.py .\results\benchmark.csv --view grid-scaling --scenario "Giờ cao điểm" --threads 4
```

Runner mặc định đo lưới 100/250/500, OpenMP 1/2/4/8 luồng và 3 lần lặp; thêm `-AllScenarios` để chạy đủ ba kịch bản. Mỗi trường hợp có baseline tuần tự. Có thể truyền `-GridSizes`, `-Threads`, `-Steps`, `-Repetitions`, `-BuildDirectory` và `-OutputPath`. CSV ghi cả kịch bản, lưới, chế độ, số luồng, thời gian và metric. Cài matplotlib tùy chọn bằng `python -m pip install matplotlib`.

## Web demo

Phiên bản trình duyệt chạy cùng luật mô phỏng xác định mà không cần cài ứng dụng desktop. Bật **Chạy song song bằng Web Workers** để chia pha lập kế hoạch cho 1–64 worker; số luồng thực tế và hiệu năng phụ thuộc trình duyệt, CPU và tải mô phỏng. Workflow GitHub Pages triển khai trang từ `web/` và dùng chung cấu hình kịch bản trong `config/scenarios.json`.

Sau khi triển khai, mở <https://nona21s.github.io/giao_thong_HPC/>. Để thử trên máy, chạy máy chủ HTTP tại thư mục gốc dự án rồi mở `/web/`; không mở trực tiếp `web/index.html` bằng giao thức `file://` vì trang tải JSON kịch bản bằng `fetch`.

## Cấu trúc

- `src/`: cấu hình, lưới 2D, RNG xác định, mô hình đèn, engine, metrics, CLI, GUI và benchmark.
- `config/scenarios.json`: kịch bản mẫu dùng chung cho GUI và CLI.
- `tests/test_all.cpp`: kiểm thử cấu hình, lưới 2D, đường đi rẽ, pha đèn, tín hiệu, tái lập theo seed và tương đương OpenMP.
- `scripts/`: benchmark runner PowerShell và script vẽ CSV tùy chọn.
- `build_windows.bat`, `run_gui.bat`: build và mở GUI trên Windows.

## Giấy phép

Dự án được phát hành theo giấy phép MIT. Xem [LICENSE](./LICENSE).
