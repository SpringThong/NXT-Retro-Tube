# NXT Retro Tube 2.8.9

Ứng dụng YouTube cho máy chơi game cầm tay — by **Nguyễn Xuân Thông**.
Chạy trên 8 bản: **NX Redux (Brick Pro) · NX Redux (Smart Pro S) · NextUI · Stock (Brick / Brick Pro) · Stock Smart Pro S · muOS · Knulli · dArkOS (R36S)**.

Bản này sửa lỗi **"Không mở được luồng (403)" khi chưa đăng nhập Google**: app tự đổi mã khách bị YouTube chặn.
Gồm toàn bộ bản **2.8.8** (xử lý YouTube từ chối, âm lượng Smart Pro S), **2.8.6** và các bản trước.

Máy đang chạy bản 2.1 trở lên tự nhận bản 2.8.9 qua **OTA** (Cài đặt → Cập nhật & giới thiệu → Cập nhật).

---

## Mới ở 2.8.9

**🛡️ Sửa lỗi 403 khi chưa đăng nhập**
- YouTube chặn một số **mã khách** (mã ẩn danh YouTube cấp cho máy khi chưa đăng nhập): mọi link video lấy bằng mã đó đều báo
  *Không mở được luồng (403)*, nên chỉ máy **chưa đăng nhập** bị, đăng nhập vào là hết.
- Nay khi link bị 403, app **tự xin mã khách mới** (yêu cầu nhỏ ~2 KB, không kèm cookie) rồi lấy lại link; các link đã lấy sẵn bằng mã cũ
  được bỏ đi để video kế tiếp không hỏng theo. yt-dlp cũng **kiểm tra link trước khi trả về** (hỏi thử 2 byte), gặp mã bị chặn thì
  đổi mã khác và nhớ mã chạy tốt cho các video sau.
- Link bị chặn kiểu này không còn bị chờ thử lại 1-2-3 giây vô ích (bản 2.8.8): app chuyển sang lấy link mới ngay.

## Mới ở 2.8.8

**🛡️ YouTube từ chối (lỗi 403)**
- Từ tháng 12/2026 YouTube trả lỗi **403** cho một số mạng (cả khi đã cập nhật yt-dlp mới nhất): video báo *không có định dạng phát được*
  hoặc *Không mở được luồng (403)*. Đây là YouTube chặn theo địa chỉ mạng, không phải yt-dlp hỏng.
- **Link từ client TV của yt-dlp** bị từ chối vài giây đầu (thời gian của quảng cáo đầu video): app nay **chờ đúng lúc YouTube cho phép**
  rồi mới phát, và nếu vẫn bị 403 thì tự thử lại sau 1, 2, 3 giây. Những video này mở chậm hơn vài giây thay vì báo lỗi.
- **Mạng bị YouTube chặn**: khi video bạn mở bị từ chối hẳn, app tự **hỏi lại qua IPv4, rồi IPv6** (mạng nhà thường có cả hai địa chỉ,
  YouTube hay chặn một trong hai) và **nhớ cách chạy được** cho lần sau. Không bị chặn thì không có gì thay đổi.
- Thêm cách lấy video dự phòng (Safari / TV kiểu khác của yt-dlp) khi cách chính bị chặn.
- Lỗi 403 hiện đúng là *YouTube từ chối mạng này* (trước đây báo nhầm *Lỗi mạng · kiểm tra Wi-Fi*); log ghi rõ lý do YouTube từ chối.

**🔄 Tự cập nhật yt-dlp**
- Khi YouTube đang chặn video mẫu, app không còn đánh dấu oan bản yt-dlp mới là "chạy thử không được": app thử lại sau.
- Bấm kiểm tra yt-dlp trong Cài đặt sẽ thử lại cả bản từng bị đánh dấu.

**🔊 Âm lượng Smart Pro S (firmware gốc)**
- Firmware Smart Pro S mới đổi tên các nút âm lượng của chip âm thanh, nên thanh âm lượng của app **đứng yên ở 50** và chỉnh trong app không ăn.
  Nay app đọc đúng mức 0–20 của firmware (20/20 = 100), **tự nhận ra nút âm lượng thật** khi bạn bấm phím âm lượng của máy,
  và **Trái / Phải trong Bảng nhanh** chỉnh được âm lượng (không vượt mức to nhất firmware cho phép).

## Mới ở 2.8.6

**🆕 Bản NX Redux cho Smart Pro S** (gói `NXT_Retro_Tube_v2.8.9_NXRedux_SmartProS.zip`)
- Máy **Smart Pro S chạy NX Redux** giờ có bản riêng: màn 16:9, mở màn hình bằng GPU Mali (tự thử nhiều cách và nhớ cách chạy được),
  âm lượng và độ sáng do NX Redux quản lý như trên Brick Pro, nút **MENU** mở Bảng nhanh. Cập nhật qua OTA như các bản khác.

**🚀 Smart Pro S mượt trở lại**
- Trên firmware Smart Pro S mới, app không mở được **GPU (Mali-G57)** của máy vì vướng một thư viện đi kèm app,
  nên cả màn hình phải vẽ bằng CPU: giao diện chọn video **tụt khung hình**, video phát chậm.
  Nay app dùng thư viện của firmware, GPU chạy lại bình thường: giao diện và video **mượt như bản 2.3 / 2.4**.
  Firmware cũ không có thư viện đó thì app tự dùng bản đi kèm.
- Máy nào vẫn phải vẽ bằng CPU thì cũng nhẹ hơn: hình video được thu về đúng cỡ hiển thị trước khi vẽ,
  trình phát nhỏ ở góc vẽ lại thưa hơn, việc lấy sẵn link nhẹ bớt khi đang phát.

**🎞️ Mọi máy**
- Đang phát mà ra ngoài duyệt danh sách (video chạy ở trình phát nhỏ hoặc bị che), bộ giải mã **không còn bị kẹt rồi chậm hơn tiếng**
  vài giây: hình nào quá giờ mà không ai xem thì bỏ đúng lúc, quay lại xem là hình khớp tiếng ngay.
- Báo cáo đã xem gửi về tài khoản Google giờ chỉ gửi **một lần** (trước đây mỗi báo cáo bị gửi hai lần).

**Vẫn còn (sửa ở bản sau):** trên **Smart Pro S (Stock)**, chọn **Nghe nền** có máy bị màn đen, không bấm được.
Tạm thời dùng **SELECT → Tắt màn hình, nghe tiếp** thay cho Nghe nền.

## Mới ở 2.8.3

**🎞️ 60 hình/giây mượt hơn**
- **720p60**: tua nhanh hay đổi chất lượng giữa chừng vẫn giữ **60 hình/giây** (trước đây có thể bị kẹt ở 30 hình tới hết video, nhìn rất giật).
- Khi máy tạm hạ xuống 30 hình ở cảnh quá nặng, giờ là **đúng 30 hình đều** (trước đây có lúc chỉ còn 10–20 hình); máy kịp lại thì **tự lên 60**.
- **1080p60**: vẫn chọn được. Cảnh nặng thì tạm 30 hình rồi lên lại 60; nếu máy hụt nhiều lần trong 1 phút, app **tự chuyển 720p60** cho mượt
  và báo một câu (chọn lại trong Chất lượng nếu muốn). Hình 1080p 50/60 được thu nhỏ trước khi đưa lên màn để nhẹ máy.
  Màn máy 1024×768 nên 720p60 và 1080p60 nhìn gần như nhau: **720p60 là lựa chọn mượt nhất** (Tự động đã ưu tiên sẵn).

**🛠️ Sửa lỗi**
- Máy chủ video trả dữ liệu lỗi giữa chừng: app **đọc lại đúng chỗ đang xem**, không còn tự nhảy sang video kế.

**🧪 Giải mã phần cứng (thử nghiệm, chỉ NX Redux)**
- **Cài đặt → Phát video → Giải mã phần cứng** (mặc định Tắt): dùng bộ giải mã video riêng của chip A133 cho video H.264, để 1080p60 nhẹ máy hơn.
  Không chạy được thì app tự quay về cách cũ; nếu app bị dừng giữa chừng khi đang dùng, lần mở sau mục này tự tắt.

## Mới ở 2.8.2

**🧸 Video thiếu nhi / hoạt hình xem được, mở nhanh**
- Video gắn nhãn "Dành cho trẻ em" (hoạt hình, nhạc thiếu nhi…) trước đây phải "giải mã luồng" 30–80 giây rồi nhiều khi báo
  *không có định dạng phát được*. Nay app lấy link bằng kiểu **YouTube Producer trên iPhone** (cách yt-dlp mới nhất cũng dùng):
  không cần giải mã, khoảng **1 giây**. App nhớ những video này, lần sau và khi tua là gọi thẳng.

**⚡ Bấm vào là phát liền**
- App lấy sẵn link của **video con trỏ đang dừng** (dừng khoảng nửa giây), kể cả khi đang xem video khác và lướt danh sách "Tiếp theo",
  cùng **video sẽ tự phát kế tiếp** (sau 20 giây xem). Lướt nhanh qua cả trăm video thì không gửi yêu cầu nào.
- Lúc một video đang mở, mọi việc chạy nền nhường chỗ cho nó. Thích / SponsorBlock / phụ đề đợi video lên hình rồi mới tải.
- **Nhẹ máy, ít bị YouTube chặn**: không lấy trước cả danh sách nữa; kiểm tra video mới của kênh chỉ chạy khi không xem video
  (3 phút sau khi mở app); khi YouTube báo "quá nhiều yêu cầu" (429) app tự nghỉ việc chạy nền vài phút, video bạn bấm vẫn mở bình thường.
- Phụ đề bị YouTube từ chối thì không gọi yt-dlp thử lại nữa (trước đây làm video đang mở chậm thêm vài giây).

**🔄 Tự cập nhật yt-dlp, lỗi thì tự quay về**
- **Cài đặt → Cập nhật & giới thiệu → Tự cập nhật yt-dlp** (mặc định Bật): mỗi ngày một lần, lúc không xem video, app tải bản yt-dlp
  **chính thức** mới nhất từ GitHub (~41 MB, cần trống ~180 MB), kiểm tra mã SHA-256, **chạy thử ngay trên máy** rồi mới dùng.
- Bản mới không khởi động được hoặc lỗi liên tục: app **tự quay về bản trước** và không cài lại bản lỗi đó.
- Dòng **yt-dlp** cho biết bản đang dùng (bấm A để kiểm tra ngay). **Quay về yt-dlp trước** (A hai lần) để tự đổi lại khi cần.
- Gói cài đã kèm sẵn **yt-dlp 2026.11.23**.

**🔊 Âm thanh**
- **Cân bằng loa trái / phải** (Cài đặt → Âm thanh): Trái / Phải để nghiêng tiếng về một bên, bên kia nhỏ lại (mỗi bước 5%); **Y** về giữa.
  Dùng khi một loa của máy nghe to hơn loa kia.
- **Tăng âm lượng tới 400%** (thêm 300 / 350 / 400%) với bộ giới hạn mới chống vỡ tiếng. Trên 250% chỉ nên dùng cho video thật sự nhỏ tiếng.

**Đã biết (sửa ở bản sau):** trên **Smart Pro S (Stock)**, chọn **Nghe nền** có máy bị màn đen, không bấm được.
Tạm thời dùng **SELECT → Tắt màn hình, nghe tiếp** thay cho Nghe nền.

## Mới ở 2.8

**🔍 Khung hình và Zoom**
- **Khung hình** (SELECT → Khung hình): **Mặc định** (đủ hình) hoặc **Lấp đầy màn hình** (phóng to cho kín màn, cắt bớt mép, giữ đúng tỉ lệ). Máy nhớ lựa chọn.
- **Zoom như trên điện thoại** (toàn màn hình): bấm **Xuống** để vào Zoom, **R1** phóng to / **L1** thu nhỏ (×1 → ×1,25 → ×1,5 → ×2 → ×2,5 → ×3),
  **D-pad** di chuyển để chọn chỗ xem, **X** đặt lại, **B** xong. Bản đồ nhỏ ở góc cho biết đang xem phần nào. Sang video khác thì tự về ×1.
- Video **4:3** không còn viền đen bốn phía khi xem toàn màn hình. Video 4:3 mà người đăng chèn sẵn sọc đen hai bên: chọn **Lấp đầy** là hết sọc.
- Phù hợp từng máy: màn 4:3 (Brick, Brick Pro, R36S) và màn 16:9 (Smart Pro S); video dọc (Shorts) chỉ phóng to vừa phải để không cắt mất mặt người.

## Mới ở 2.7

**📺 Kênh và danh sách phát**
- **Danh sách phát của kênh**: trong trang kênh bấm L1/R1 để đổi giữa **Video** và **Danh sách phát** (gom theo bộ, như app YouTube).
- Mở một bộ: các tập theo đúng thứ tự, hết tập tự sang tập sau, hết bộ thì dừng. Bộ xếp tập mới lên đầu được **tự đảo lại**
  để xem từ tập 1; **Y** đổi thứ tự, **X** lưu cả bộ vào Thư viện.
- **Tab Đăng ký có hàng kênh** ở trên như YouTube web: bấm Lên từ hàng video đầu, Trái/Phải chọn kênh, A mở kênh.
- **Ảnh đại diện thật của kênh** thay cho chữ viết tắt (kênh đăng ký và kênh gặp trong kết quả tìm kiếm).

**🎮 Thao tác**
- **Bấm B khi đang xem** thì về đúng danh sách đã mở video (bộ, kênh, tìm kiếm, thư viện).
- **Chọn nút cạnh trình phát**: bấm Lên để sang Theo dõi · Xem sau · Tải về · Chất lượng · Tốc độ, A để bấm.
- **Hướng dẫn phím ngay trong máy**: Cài đặt → Hướng dẫn phím, 8 phần, gồm cả các thao tác bấm 2 lần, 3 lần.
- Thư viện chứa được **30 danh sách phát**; đứng ở một danh sách bấm START hai lần để xóa.

**🎨 Icon đồng bộ cho bộ app NXT**
- **Stock / Stock Smart Pro S**: icon Tube nhỏ lại, cân giữa ô, có viền tối nên rõ trên nền xanh. Các app NXT khác trong `Apps/`
  (Music, Movie, BookNest, BrickTok, NXT File) được đổi sang cùng bộ icon mỗi khi mở Tube; icon cũ được giữ lại.
- **NX Redux**: menu Tools hiện bộ icon màu cho cả 6 app NXT (engine của NXT Icon Repair). Máy đã cài NXT Icon Repair thì
  công cụ đó vẫn giữ quyền chọn kiểu icon.

## Mới ở 2.6
- **Đăng ký kênh đồng bộ hai chiều**, giống nút Thích: kênh đã đăng ký trên điện thoại / máy tính hiện "đã đăng ký" trên máy;
  hủy đăng ký ở đâu thì nơi kia cũng theo.
- **Kênh đăng ký trên tài khoản Google tự vào tab Kênh** khi mở app (không cần nhập tay từ Google Takeout nữa).
- "Báo video mới của kênh" nhẹ máy hơn khi theo dõi nhiều kênh: mỗi đợt kiểm tra 40 kênh.
- **Gửi lịch sử xem về tài khoản**: máy gửi theo cách của app YouTube trên TV, nhưng hiện YouTube chỉ thỉnh thoảng mới ghi,
  nên video xem trên máy **có thể không hiện** trong lịch sử trên điện thoại / máy tính. Chiều ngược lại chạy ổn định:
  video xem dở trên điện thoại / máy tính hiện ở tab **Xem tiếp** trên máy.

## Mới ở 2.5
- Mọi tính năng của bản thử 2.4.1 có mặt trên **cả 7 bản**, không chỉ NX Redux.

## Mới ở 2.4.1 (nay có trên mọi bản)

**📱 Điều khiển bằng điện thoại**
- Máy đóng vai một chiếc TV cho app YouTube trên điện thoại: chọn video trên điện thoại, phát trên máy; điện thoại điều khiển
  phát / dừng / tua / bài tiếp. Không cần đăng nhập trên máy.
- Cách ghép: Cài đặt → Tài khoản & kênh → Điều khiển bằng điện thoại → A lấy mã 12 số, rồi nhập mã:
  - **Android**: app YouTube › ảnh đại diện › Cài đặt › Xem trên TV › Liên kết bằng mã TV.
  - **iPhone / iPad**: nút truyền (cast) ở đầu app › Liên kết bằng mã TV. Không thấy nút truyền: Cài đặt iPhone ›
    Quyền riêng tư & Bảo mật › Mạng cục bộ › bật cho YouTube.

**🔄 Đồng bộ với tài khoản Google**
- **Thích** và **Đăng ký kênh** trên máy được lưu vào tài khoản Google, và ngược lại.
- Video đã thích trên điện thoại / máy tính hiện sẵn "Bỏ thích" trên máy; Thư viện có tab **Đã thích (Google)**.

**🎵 YouTube Music**
- Tìm bài hát: ở kết quả tìm bấm SELECT → Tìm trong: Bài hát (YouTube Music).
- **Mix nhạc từ bài này**: danh sách phát liên tục; ở chế độ nghe nhạc, hết danh sách app tự nối Mix.

**🎚️ Âm thanh & pin**
- Bộ chỉnh âm **EQ** (Cài đặt → Âm thanh): Trầm mạnh, Giọng hát, Loa nhỏ của máy, Tai nghe, Rock / EDM.
- **Tắt màn hình, nghe tiếp** ngay trong menu SELECT: tiếng vẫn chạy, đỡ tốn pin, bấm phím bất kỳ để bật lại.

## Mới ở 2.4

**👤 Tài khoản Google & xem tiếp**
- **Đăng nhập Google** bằng mã + mã QR (google.com/device). "Dành cho bạn" là đề xuất của chính bạn, tab **Đăng ký** là video
  mới của kênh bạn đăng ký. Nên dùng tài khoản phụ.
- Tab **Xem tiếp**: video xem dở trên điện thoại / web / TV hoặc trên máy này, mở là phát tiếp đúng chỗ.
- "Dành cho bạn" / "Đăng ký" cuộn không dừng.

**⚙️ Cài đặt gọn thành 9 mục**
Tài khoản & kênh · Phát video · Âm thanh · Phụ đề · Giao diện · Tải về & bộ nhớ · Pin, phím & hệ thống · Chế độ trẻ em ·
Cập nhật & giới thiệu. L1/R1 chuyển nhanh giữa các mục.

**🎨 Giao diện**
- 6 bộ màu: Retro cam, YouTube đỏ, Đại dương, Rừng xanh, Neon hồng, Đen tuyền.
- Ẩn / đổi thứ tự tab trang chủ, thêm tối đa 4 tab theo từ khóa, ẩn từng biểu tượng trên thanh trạng thái.
- Nút gợi ý có màu; tên video tiếng **Hàn, Nhật, Trung, Thái** hiện đúng chữ.

**💾 Tải về & file**
- Video 720p, video + file **MP4**, nhạc **M4A / Opus / MP3**; file có tên dễ đọc ở thư mục `NXT Tube` gốc thẻ nhớ.

**▶️ Khi xem video**
- Bỏ qua đoạn tài trợ (**SponsorBlock**), **chương** và ảnh xem trước khi tua, lặp video / danh sách / ngẫu nhiên, **lặp A–B**.
- Âm lượng tới 250% chống vỡ tiếng, Giọng nói rõ, **khóa phím** khi bỏ túi.
- **Chế độ nghe nhạc** tắt hình, mát máy; tự tiết kiệm pin khi pin dưới 20%.

**📚 Danh sách phát, kênh, tìm kiếm**
- "Yêu thích" + tối đa 7 danh sách phát của bạn.
- Báo video mới của kênh theo dõi, tùy chọn tự tải khi đang sạc.
- Bộ lọc tìm kiếm (thời gian, thời lượng, sắp xếp, trực tiếp); nhập kênh từ Google Takeout.

---

## Tải về

| Máy / ROM | File |
|---|---|
| TrimUI Brick Pro — NX Redux | `NXT_Retro_Tube_v2.8.9_NXRedux.zip` |
| TrimUI Smart Pro S — NX Redux | `NXT_Retro_Tube_v2.8.9_NXRedux_SmartProS.zip` |
| TrimUI Brick / Brick Pro — NextUI | `NXT_Retro_Tube_v2.8.9_NextUI.zip` |
| TrimUI Brick / Brick Pro — Stock | `NXT_Retro_Tube_v2.8.9_Stock.zip` |
| TrimUI Smart Pro S — Stock | `NXT_Retro_Tube_v2.8.9_Stock_SmartProS.zip` |
| muOS | `NXT_Retro_Tube_v2.8.9_muOS.zip` |
| Knulli | `NXT_Retro_Tube_v2.8.9_Knulli.zip` |
| R36S — dArkOS | `NXT_Retro_Tube_v2.8.9_dArkOS_R36S.zip` |

Mỗi gói có file **HUONG_DAN** (hướng dẫn cài và dùng). Các file `ota-app-*.zip`, `ota.json`, `ota.json.sig` dùng cho cập nhật
OTA, người dùng không cần tải.

## Cài đặt

Giải nén gói đúng máy rồi chép vào thẻ nhớ (chép đè nếu đã có bản cũ, dữ liệu của bạn vẫn giữ nguyên):

| ROM | Chép vào thẻ nhớ | Mở app ở |
|---|---|---|
| NX Redux (Brick Pro / Smart Pro S) | `Tools/NXT Retro Tube.pak` → `Tools/` | Tools |
| NextUI | `Tools/tg5040/NXT Retro Tube.pak` → `Tools/tg5040/` | Tools |
| Stock / Stock Smart Pro S | `Apps/NXT_Retro_Tube` → `Apps/` | Apps |
| muOS | `MUOS/application/NXT Retro Tube` → `MUOS/application/` | Applications |
| Knulli | thư mục `roms` → phân vùng dữ liệu (có sẵn `roms/`) | Ports (cập nhật danh sách game trước) |
| dArkOS R36S | thư mục `ports` → thẻ game (EASYROMS) | Ports (Start → Game settings → Update gamelists) |

Cần Wi-Fi. Máy đã có bản 2.1 trở lên thì không cần chép tay: vào **Cài đặt → Cập nhật & giới thiệu → Cập nhật**,
bấm **A** để kiểm tra, **A hai lần** để tải và cài, rồi **A** để mở lại app.

## Cách sử dụng

### Phím cơ bản
| Màn hình | Phím |
|---|---|
| Trang chủ / Thư viện | D-pad chọn · **A** xem · **Y** tìm kiếm · **X** Xem sau · **L1/R1** đổi mục con · **L2/R2** đổi mục chính · **START** làm mới · **SELECT** mở lại video đang phát · **B** thoát |
| Xem video | **A** phát/dừng · **Trái/Phải** tua 10 giây · **L2/R2** tua 60 giây · **L1/R1** video trước/sau · **X** chất lượng · **START** tốc độ · **SELECT** tùy chọn · **Y** toàn màn hình · **Xuống** hàng Tiếp theo · **B** về |
| Tìm kiếm | **A** gõ · **B** xóa chữ · **Y** dấu cách · **X** xóa hết · **SELECT** bật/tắt Telex · **START** tìm · **L1/R1** lượt tìm gần đây |
| Cài đặt | **A** mở mục · **B** quay lại · **L1/R1** sang mục bên cạnh |

Bảng nhanh (Tiếp tục · Tắt màn hình vẫn nghe · Nghe nền · Thoát): nút **Home** bên hông trên Brick / Brick Pro,
**MENU** trên Smart Pro S, **R3** trên R36S. Có thể đổi phím ở **Cài đặt → Pin, phím & hệ thống → Đổi phím**.

### Đăng nhập Google
1. **Cài đặt → Tài khoản & kênh → Tài khoản Google**, bấm **A**: máy hiện mã và mã QR.
2. Trên điện thoại mở **google.com/device** (hoặc quét QR), nhập mã, chọn tài khoản, bấm **Cho phép**.
3. Xong: trang chủ có **Dành cho bạn**, **Đăng ký**, **Xem tiếp** của tài khoản bạn. Nên dùng tài khoản phụ.

### Điều khiển bằng điện thoại
1. **Cài đặt → Tài khoản & kênh → Điều khiển bằng điện thoại**, bấm **A** để lấy mã 12 số.
2. Nhập mã trên điện thoại (điện thoại và máy dùng mạng nào cũng được):
   - **Android**: app YouTube › ảnh đại diện › Cài đặt › **Xem trên TV** › **Liên kết bằng mã TV**.
   - **iPhone / iPad**: nút **truyền** (hình màn hình có sóng) ở đầu app › **Liên kết bằng mã TV**.
     Không thấy nút truyền: Cài đặt iPhone › Quyền riêng tư & Bảo mật › **Mạng cục bộ** › bật cho YouTube.
3. Mở video trên điện thoại, bấm nút truyền, chọn **NXT Retro Tube**: video phát trên máy, điện thoại dùng để phát / dừng / tua / qua bài.

Chỉ cần ghép một lần, lần sau máy tự hiện trong danh sách truyền. Trong bảng ghép: **A** lấy mã mới, **X** tắt, **B** đóng.

### Thích, đăng ký, tab Đã thích
- Đang xem: **SELECT → Thích video này** (đã thích thì hiện **Bỏ thích**). Lưu luôn vào tài khoản Google.
- **Theo dõi kênh** trên máy = đăng ký kênh trên tài khoản, và ngược lại: đăng ký / hủy trên điện thoại thì máy cũng theo.
- Tab **Kênh** tự có các kênh bạn đăng ký trên tài khoản Google.
- **Thư viện → Đã thích (Google)**: video bạn đã thích trên điện thoại, máy tính hay máy này.

### YouTube Music và Mix
- Tìm bài hát: tìm như bình thường, ở kết quả bấm **SELECT → Tìm trong: Bài hát (YouTube Music)**.
- Đang nghe một bài: **SELECT → Mix nhạc từ bài này** để có danh sách phát liên tục.
- Bật **Chế độ nghe nhạc** (SELECT khi xem): tắt hình cho mát máy, hết danh sách app tự nối Mix.

### Âm thanh và pin
- **EQ**: **Cài đặt → Âm thanh → Bộ chỉnh âm (EQ)**: Trầm mạnh, Giọng hát, Loa nhỏ của máy, Tai nghe, Rock / EDM.
- Âm lượng tới 400% (**Cài đặt → Âm thanh → Tăng âm lượng**), có chống vỡ tiếng; **Cân bằng loa trái / phải** ngay bên dưới (Y về giữa).
- **SELECT → Tắt màn hình, nghe tiếp**: tiếng vẫn chạy, bấm phím bất kỳ để bật lại màn hình.
- **Nghe nền**: đang phát, về trang chủ bấm **B → Nghe nền (chỉ tiếng)**. Mở lại app để quay về đúng chỗ.
- **SELECT → Khóa phím** khi bỏ túi; bấm **SELECT 3 lần** để mở khóa.

### Khi xem video (menu SELECT)
- **Tải về · video, MP4, nhạc**: chọn video 720p, file MP4, nhạc M4A / Opus / MP3. File nằm ở thư mục `NXT Tube` gốc thẻ nhớ.
- **Chương**: nhảy tới chương; khi tua có ảnh nhỏ xem trước.
- **Lặp lại**: tắt / 1 video / cả danh sách / ngẫu nhiên. **Lặp đoạn A–B**: đánh dấu điểm đầu, điểm cuối.
- **Thêm vào danh sách phát** / **Lưu vào Xem sau**.
- **Tốc độ phát**, **Phụ đề** (có phụ đề dịch tự động).
- Bỏ qua đoạn tài trợ: **Cài đặt → Phát video → Bỏ qua quảng cáo trong video** (tự bỏ qua / chỉ báo / tắt);
  đoạn đã đánh dấu hiện màu vàng trên thanh tua.

### Kênh và danh sách phát
- Mở kênh từ tab **Kênh theo dõi**, từ hàng kênh ở tab **Đăng ký**, hoặc từ kết quả tìm kiếm.
- Trong trang kênh: **L1/R1** đổi giữa **Video** và **Danh sách phát**; **A** mở một bộ.
- Trong một bộ: **A** phát từ tập đang chọn · **X** lưu cả bộ vào Thư viện · **Y** đảo thứ tự tập · **B** về kênh.
- Đang xem bấm **B** để về lại danh sách các tập.

### yt-dlp
Phần đọc video YouTube. App tự cập nhật mỗi ngày (xem **Cài đặt → Cập nhật & giới thiệu → yt-dlp**). Nếu bản mới làm nhiều video
không mở được, chọn **Quay về yt-dlp trước** (A hai lần).

### Hướng dẫn phím trong máy
**Cài đặt → Hướng dẫn phím**: L1/R1 đổi phần, Lên/Xuống cuộn. Có đủ phím của từng màn hình và các thao tác đặc biệt.

### Giao diện
**Cài đặt → Giao diện**: chọn 1 trong 6 bộ màu, ẩn / đổi thứ tự tab trang chủ, thêm tối đa 4 tab theo từ khóa,
ẩn biểu tượng trên thanh trạng thái.

### Khi có lỗi
Gửi tác giả file `NXT_Tube_Log.txt` trong thư mục app, kèm mô tả ngắn lỗi xảy ra lúc nào.

## Ủng hộ tác giả
Nếu thấy app hữu ích, bạn có thể ủng hộ qua mục **Cài đặt → Cập nhật & giới thiệu → Tác giả · Ủng hộ** trong app. Cảm ơn mọi người! ❤️
