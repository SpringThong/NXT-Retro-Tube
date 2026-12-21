# NXT Retro Tube 2.8.9 — NX Redux (TrimUI Smart Pro S)

Bản dành cho máy **TrimUI Smart Pro S (TG5050, chip A523)** chạy **NX Redux**.
Máy Brick / Brick Pro chạy NX Redux dùng gói `NXT_Retro_Tube_v2.8.9_NXRedux.zip`, máy Smart Pro S chạy firmware gốc dùng gói `Stock_SmartProS`.

## Cài đặt
Chép thư mục `Tools/NXT Retro Tube.pak` vào `Tools/` trên thẻ nhớ NX Redux của máy Smart Pro S (chép đè nếu đã có bản cũ). Mở từ **Tools**.
Nếu không thấy app trong Tools, chép vào `Tools/tg5050/` thay vì `Tools/`.

Cần Wi-Fi. Dữ liệu (lịch sử, xem sau, kênh, video đã tải) nằm ở `.userdata/shared/nxt-retro-tube`.
Đã dùng bản Brick Pro trên một thẻ khác: chép thư mục `nxt-retro-tube` này sang thẻ mới để giữ lịch sử, kênh, tài khoản.

**Cập nhật**: từ bản này, app trên Smart Pro S (NX Redux) **cập nhật qua OTA** như các bản khác
(Cài đặt → Cập nhật & giới thiệu → Cập nhật), nhận đúng gói **NX Redux · Smart Pro S**.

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

## Điểm riêng trên Smart Pro S
- **Màn 16:9 (1280×720)**: giao diện rộng hơn (4 video mỗi hàng, 5 video "Tiếp theo"); video toàn màn hình dùng hết màn ở độ phân giải gốc.
- **GPU Mali-G57**: app tự thử lần lượt các cách mở màn hình (thư viện của NX Redux → SDL hệ thống → SDL firmware → cuối cùng vẽ bằng CPU)
  và **nhớ cách chạy được** cho các lần sau. Lần mở đầu tiên có thể lâu hơn vài giây.
- **Âm lượng, độ sáng** do NX Redux quản lý như trên Brick Pro (phím âm lượng của máy, thanh âm lượng trong app).
- **Nút MENU** mở **Bảng nhanh** của app (Tiếp tục · Tắt màn hình vẫn nghe · Nghe nền · Thoát). Nút **Home** là của NX Redux.
- Không có mục **Giải mã phần cứng** (chỉ chip A133 của Brick Pro có) và mục **Icon trong menu Tools** (chỉ dành cho launcher NX Redux trên Brick / Brick Pro).
- Gặp lỗi (không lên hình, phím sai, không có tiếng…): gửi tác giả tệp
  `.userdata/shared/nxt-retro-tube/cache/nxt-retro-tube-run.txt` (và `NXT_Tube_Log.txt` trong cùng thư mục nếu có). Bản sửa sẽ đến qua OTA.

## Tính năng chính (2.8.9)
- Gồm mọi tính năng của bản 2.8.9 trên các máy khác: 720p60 mượt (tua vẫn giữ 60 hình), 1080p60 tự chuyển 720p60 khi quá nặng,
  video thiếu nhi mở nhanh, bấm là phát liền, tự cập nhật yt-dlp (lỗi thì tự quay về), cân bằng loa trái / phải, tăng âm lượng tới 400%.
- Đăng nhập Google (Dành cho bạn, Đăng ký, Xem tiếp, Thích / Đăng ký đồng bộ), điều khiển bằng điện thoại, YouTube Music, EQ, SponsorBlock,
  chương, lặp A–B, Chế độ trẻ em, phụ đề dịch tự động, tải về máy, Nghe nền, Khung hình (Mặc định / Lấp đầy) và Zoom trong toàn màn hình.

## Phím
| Màn hình | Phím |
|---|---|
| Mọi nơi | MENU: Bảng nhanh · Nguồn: tắt/bật màn hình · Âm lượng ± |
| Trang chủ / Thư viện | D-pad chọn · A xem · Y tìm kiếm · X Xem sau · L1/R1 đổi mục con · L2/R2 đổi mục chính · START làm mới · SELECT mở lại video đang phát · B thoát (đang phát thì hỏi Nghe nền / Thoát) |
| Xem video | A phát/dừng · Trái/Phải tua 10 giây · L2/R2 tua 60 giây · L1/R1 video trước/sau · X chất lượng · START tốc độ · SELECT tùy chọn · Y toàn màn hình · Xuống: hàng Tiếp theo · B về |
| Hàng Tiếp theo | Trái/Phải chọn (không tua) · L2/R2 nhảy 4 video · A xem · Lên quay lại |
| Tìm kiếm | A gõ (phím #+= mở ký hiệu, abc về chữ) · B xóa chữ / về · Y dấu cách · X xóa hết · SELECT Telex · START tìm · L1/R1 lượt tìm gần đây · L2/R2 đổi mục chính |

Hướng dẫn đầy đủ từng phím có ngay trong máy: **Cài đặt → Hướng dẫn phím**.

## Chế độ trẻ em (phụ huynh quản lý)
Vào **Cài đặt → Chế độ trẻ em**. Lần đầu bật sẽ yêu cầu đặt **mã PIN phụ huynh 4 số** (nhập 2 lần).
Nhập số: Lên/Xuống đổi số · Trái/Phải chuyển ô · A xác nhận · X nhập lại · B hủy.

Khi Chế độ trẻ em bật:
- **Lọc nội dung:** mọi lượt tìm và trang chủ dùng **Chế độ hạn chế của YouTube**; trang chủ thành các mục cho bé
  (Cho bé · Hoạt hình · Nhạc thiếu nhi · Học tiếng Anh · Truyện cổ tích · Khoa học vui · Kênh đã duyệt).
- **Mã PIN** cần để vào Cài đặt, thoát app (nút thoát / Bảng nhanh / hộp thoại thoát) và cho xem thêm giờ.
- **Giới hạn mỗi ngày:** bạn tự chỉnh (mặc định 60 phút, Trái/Phải đổi 15 phút, tối đa 8 giờ, hoặc "Không giới hạn").
  Hết giờ: video dừng, hiện "Hết giờ xem hôm nay rồi!"; phụ huynh bấm A + PIN để cho thêm 15 phút
  (hoặc Cài đặt → Chế độ trẻ em → "Cho xem thêm 15 phút hôm nay"). Thời gian chỉ tính lúc video đang phát.
- **Khung giờ được xem:** "Được xem từ … đến …" (mặc định cả ngày). Ngoài giờ app khóa xem, PIN mở cho hôm nay.
  Cần đồng hồ máy đúng giờ (bật Wi-Fi để máy tự chỉnh giờ / chỉnh trong cài đặt máy).
- **Nhắc nghỉ mắt:** Tắt / 15 / 20 / 30 / 45 / 60 phút (mặc định 30): xem liền chừng ấy thì tạm dừng 1 phút, sau đó bấm A xem tiếp.
- **Chỉ xem kênh đã duyệt:** bật lên thì bé chỉ thấy video của các kênh phụ huynh đã duyệt (an toàn nhất).
  Thêm kênh: Kênh đã duyệt → **Y** → chọn từ các kênh đang theo dõi / đã xem / kênh của video đang phát. X bỏ duyệt.
  Mẹo: trước khi bật, mở vài video của kênh muốn cho bé xem (ví dụ POPS Kids) rồi theo dõi kênh đó để dễ chọn.
- **Từ khóa cấm:** Từ khóa cấm → **Y** → gõ từ (có Telex) → START/Thêm. Video có tiêu đề hoặc tên kênh chứa từ đó bị ẩn,
  tìm từ đó bị chặn. Không phân biệt hoa thường và dấu ("ma" chặn cả "Ma", "mà", "má").
- **Báo cáo xem của bé:** số phút xem 7 ngày gần nhất và danh sách video bé đã xem (giờ, kênh, thời lượng). X xóa danh sách.

Lưu ý: app chỉ khóa được **bên trong app** — bé vẫn có thể thoát ra menu máy bằng phím của hệ thống hoặc tắt máy.
Chế độ hạn chế của YouTube không lọc được 100%: muốn chắc chắn hãy bật "Chỉ xem kênh đã duyệt".
Quên mã PIN: xóa tệp `kids.json` trong thư mục dữ liệu của app (bằng máy tính) — các cài đặt trẻ em sẽ về mặc định.

## Phụ đề dịch tự động (mới ở 1.5)
Xem video nói tiếng nước ngoài, app tự hiện **phụ đề dịch sang ngôn ngữ của bạn** ở cuối khung hình
(ví dụ bạn dùng app tiếng Việt, xem video tiếng Anh/Nhật/Hàn… → phụ đề tiếng Việt). Phụ đề và bản dịch lấy từ YouTube
(phụ đề của kênh hoặc phụ đề tự động của YouTube, YouTube dịch máy), nên **cần mạng** và chỉ có với video YouTube có phụ đề.

**Cài đặt → Phụ đề:**
- **Tự động** (mặc định): chỉ hiện khi video nói tiếng khác ngôn ngữ của bạn. **Luôn bật**: hiện cả với video cùng ngôn ngữ. **Tắt**.
- **Ngôn ngữ phụ đề:** "Theo app" (Tiếng Việt hoặc English theo ngôn ngữ giao diện), hoặc chọn: Tiếng Việt, English, Español,
  Français, Deutsch, Português, Italiano, Bahasa Indonesia (có sẵn), **Tiếng Hàn, Tiếng Nhật, Tiếng Trung, Tiếng Thái** (cần tải gói chữ).
- **Tải gói chữ:** chọn ngôn ngữ đó rồi bấm **A** (một lần; Hàn ~10 MB, Nhật ~9 MB, Trung ~17 MB, Thái <1 MB). Phần ghi chú hiện % đang tải.
  Gói chữ (font Noto Sans của Google, giấy phép SIL OFL) được kiểm tra mã SHA-256 rồi lưu vào `.userdata/shared/nxt-retro-tube/fonts`. Xóa thư mục đó để gỡ.
- **Cỡ chữ phụ đề:** Nhỏ / Vừa / Lớn.

**Đổi riêng cho video đang xem:** SELECT (Tùy chọn video) → **Phụ đề**, bấm A để đổi: Theo cài đặt → Bật · dịch (sang ngôn ngữ của bạn)
→ Ngôn ngữ gốc (phụ đề gốc, không dịch) → Tắt. Dòng ghi chú cho biết đang hiện gì (ví dụ "Phụ đề: Tiếng Việt (dịch từ English)") hoặc vì sao không có.

Lưu ý: video không có phụ đề (kể cả phụ đề tự động) thì không dịch được; bản dịch là dịch máy của YouTube nên có chỗ chưa mượt;
video đã tải về máy xem không cần mạng thì không có phụ đề.

## Cập nhật OTA (mới ở 2.0)
- **Cài đặt → Cập nhật (OTA)**: bấm **A** để kiểm tra. Có bản mới thì dòng ghi chú hiện số phiên bản, dung lượng và nội dung thay đổi;
  bấm **A hai lần** để tải và cài. Xong bấm **A** lần nữa để khởi động lại app với bản mới.
- **Tự kiểm tra cập nhật** (mặc định Bật): mỗi ngày một lần khi có Wi-Fi, app chỉ **báo** có bản mới, không tự cài.
- App tự nhận ra ROM và loại máy (Brick, Brick Pro, Smart Pro S, R36S…) để tải đúng gói (bản này nhận gói **NX Redux · Smart Pro S**). Chỉ phần thay đổi được tải:
  app (vài MB), yt-dlp (~30 MB, khi YouTube thay đổi) hoặc Deno.
- An toàn: bản cập nhật được tác giả **ký số**; app kiểm tra chữ ký và mã SHA-256 của từng tệp, sai là bỏ. Bản cũ được giữ lại:
  nếu bản mới không mở được 2 lần liên tiếp, app tự quay về bản cũ.
- Cần Wi-Fi và còn trống khoảng 100 MB trên thẻ nhớ khi cập nhật yt-dlp / Deno.

## Nghe nền
Đang phát video, bấm B ở trang chủ → "Nghe nền (chỉ tiếng)": app tắt hình, về menu, tiếng vẫn phát và tự chuyển video tiếp.
Mở lại app từ Tools để quay về đúng chỗ đang nghe.

## Đổi phím
Cài đặt → Đổi phím: chọn chức năng, bấm A rồi bấm nút muốn gán (hai chức năng sẽ đổi chỗ cho nhau).
Y = đổi chỗ A/B nhanh, X = về mặc định. D-pad và nút logo không đổi được.


## Tác giả & ủng hộ
NXT Retro Tube do **Nguyễn Xuân Thông** làm. Nếu thấy app hữu ích, bạn có thể ủng hộ tác giả:
- MoMo: **0339838267**
- Ngân hàng Vietcombank (VCB): **0581000786219**
- PayPal: **thongkhung2@gmail.com**

Trong app: Cài đặt → **Tác giả · Ủng hộ**.

## Khi có lỗi
Gửi lại `NXT_Tube_Log.txt` (trong thư mục app) và `.userdata/shared/nxt-retro-tube/cache/ytdlp-helper-0.txt`.

Ứng dụng không liên kết với YouTube/Google. Giấy phép: thư mục `licenses`.
