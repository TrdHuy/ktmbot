# Sổ tay cách chơi

Ghi cách người chơi thật làm từng hoạt động trong game. Đọc sổ này trước khi viết luật cho bot hoặc test gameplay.

> **Đã khóa, chỉ sửa khi owner cho phép.** Không ai được đổi file này, kể cả câu chữ, khi owner chưa đồng ý rõ ràng trước, giống `docs/architecture.md`.
> Muốn đổi thì gửi owner bằng chứng và câu chữ đề xuất. Được đồng ý mới sửa, trong PR riêng, dẫn link lời đồng ý.

- Mỗi mục có: tình huống và cách chơi; NPC, map, vật phẩm, điều kiện kèm ID; nguồn; trạng thái; ngày và commit source.
- Nguồn mâu thuẫn thì tin theo thứ tự: server chạy thật, source/config, owner, web. Riêng "nên chơi kiểu nào" theo ý owner.
- Mục chỉ có trên web không được làm luật cho bot.
- Số liệu ở đây để người đọc hiểu. Bot vẫn phải tra config server lúc chạy.

## Truy nã Hải Tặc

- Ngày khảo sát: 26/12/2026. Source server: `KiemTheMobile.GameServer` commit `c0f5a92`, cây `GameServer/KiemThe`.
  Config: `ktmbot-qa/bundle/resources/Config`. `P:` bên dưới là `Core/Task/TaskManager/PirateTaskManager.cs`.
- Trạng thái dùng ở đây: **theo source/config** (đọc code, chưa chạy server) và **đo từ log bot thật**. Chưa mục nào
  được kiểm bằng lượt chơi Hải Tặc thật.

### 1. Nhận nhiệm vụ

- **Cách chơi:** tới Bổ Đầu Hình Bộ, chọn "Tiếp nhận". Server đã chọn sẵn ngẫu nhiên một hải tặc hợp cấp; hội thoại ghi tên
  hải tặc và tên map.
- **NPC:** 2994 Bổ Đầu Hình Bộ, vừa giao vừa nhận trả, có ở 7 thành: Phượng Tường, Biện Kinh, Tương Dương, Thành Đô,
  Dương Châu, Đại Lý, Lâm An.
- **Điều kiện:** cấp 50 trở lên, uy danh 20 trở lên, đã vào phái, còn lượt, không giữ nhiệm vụ Hải Tặc khác. Chữ của NPC ghi
  "tối thiểu 10 uy danh" nhưng code đòi 20.
- **Uy danh lấy ở đâu:** nhiệm vụ chính tuyến 342 "Mười Năm" (cấp 50) thưởng 21, xong là đủ. Nghĩa Quân chỉ cho 2 uy danh
  mỗi ngày, ở nhiệm vụ liên tiếp thứ 10.
- **Lưu ý:** nếu server chưa chọn sẵn nhiệm vụ thì lần bấm đầu không mở hội thoại, bấm lại lần nữa.
- **Nguồn:** `Network/KT_TCPHandler_NPCAndItem.cs:113-123`; `P:271-347, 610, 968-1061, 1243-1278`;
  `ProcessTask.cs:434-466`; `KT_Task/SystemTasks.xml`; `MapConfig/*/npcs.xml`.
- **Trạng thái:** theo source/config.

### 2. Các lựa chọn của NPC

| Mã | Chữ | Bot |
|---|---|---|
| 1 | Tiếp nhận | Chọn khi chưa có nhiệm vụ |
| 2 | Hoàn Thành | Chọn khi đã hạ hải tặc |
| 3 | Ta muốn hủy nhiệm vụ | Chỉ khi luật cho phép; mất 1 lượt |
| **2525** | **Hoàn Thành nhanh (300 đồng)** | **Không bao giờ chọn: trừ 300 đồng** |
| 4 | Thông tin | Không cần |
| 5 | Ta muốn đổi phần thưởng | Chưa làm (mục 7) |

- **Nguồn:** `P:538-666`, trừ đồng ở `P:808-951`. **Trạng thái:** theo source/config.

### 3. Lượt trong ngày

- 6 lượt mỗi ngày. **Trả xong và hủy đều mất 1 lượt.** Sang ngày mới (giờ máy chủ) thì đủ lượt lại.
- NPC ghi "Tổng số lượt **còn lại** N", khác Nghĩa Quân (ghi số đã làm).
- Hết lượt mà còn giữ nhiệm vụ chưa xong thì NPC chỉ mở bảng thông tin, không hủy được; hạ được hải tặc thì vẫn trả được.
- **Nguồn:** `P:293, 556-562, 788-790, 1006`; `Core/Player/KPlayer_Data.cs:109-133`. **Trạng thái:** theo source/config.

### 4. Đi tìm và đánh hải tặc

- Mỗi nhiệm vụ là hạ **1 hải tặc có tên**, ở map ngoài trời, **dùng chung với mọi người chơi**. Mỗi con chỉ có một, chết
  300 giây sau mới có lại. 128 nhiệm vụ, 32 map, 4 con mỗi map.

| Cấp người chơi | Cấp hải tặc | Máu | Map | Danh Bổ Lệnh | EXP | Uy danh |
|---|---|---|---|---|---|---|
| 50–59 | 55 | 507.800 | 86–92 | 1 | 100.000 | 1 |
| 60–69 | 65 | 992.100 | 94–98 | 2 | 120.000 | 1 |
| 70–79 | 75 | 1.181.900 | 100–104, 106 | 3 | 140.000 | 2 |
| 80–89 | 85 | 1.341.700 | 107–111, 113 | 4 | 160.000 | 2 |
| 90 trở lên | 95 | 3.778.200 | 114–121 | 5 | 180.000 | 2 |

- **Ai được tính:** người đánh **đòn cuối**, không phải người gây nhiều sát thương nhất. Đồng đội của người đó cũng được tính
  nếu cùng map, đứng cách xác không quá 2000 và còn sống. Người lạ đánh đòn cuối thì mất công, phải chờ con sau.
- **Hải tặc đánh thế nào:** tự đuổi trong tầm 600 quanh chỗ đứng; miễn nhiễm các hiệu ứng khống chế ngũ hành; dùng kỹ năng
  phái, sát thương gốc khoảng 220–350 mỗi đòn; 14 trong 28 con nhóm cấp 50 có vầng độc quanh người.
- **Hồi máu:** nhóm cấp 50 hồi khoảng 226 máu mỗi 5 giây khi có người ở gần.
- **Chết giữa trận:** theo code thì hải tặc không đầy máu lại ngay và ngừng hồi khi không còn ai ở gần, nên quay lại đánh tiếp
  được. **Phải kiểm trên server thật trước khi dựa vào điều này.** Từ cấp 50, bị quái giết thì đồ mặc giảm độ bền.
- **Nguồn:** `KT_Monster/Monsters.xml`, `MapConfig/*/Monsters.xml`; `MonsterZone.cs:1009-1016`; `MonsterDeadHelper.cs:105-110,
  204-226, 635-807`; `Monster_AI.cs:164-231, 373-421`; `GameObject_Events.cs:393-418`; `DeathPunish` (độ bền).
- **Trạng thái:** theo source/config.

### 5. Bot cấp 50 có đánh nổi không

- **Đủ sức hạ về sát thương:** bot chùy Minh Giáo cấp 47 (`ktb01d764f1`) hạ boss chính tuyến 452 (151.970 máu) trong khoảng
  15 phút, tính trên log gói đánh thì gây khoảng 280 máu mỗi giây. Với 507.800 máu là khoảng 30–50 phút. Bot yếu hơn (khoảng
  70 máu mỗi giây ở cấp 39) cần 2 giờ trở lên.
- **Chưa chắc sống sót:** bot cấp 42–47 chỉ có 1.000–1.400 máu. Quái và boss chính tuyến đánh tối đa 15 mỗi đòn nên bot không
  chết; hải tặc đánh gốc 220–350, tức khoảng 3–6 đòn trúng là chết. Tỉ lệ đòn quái trúng bot đo được là 16–26%, nhưng
  chưa biết tỉ lệ đó với hải tặc.
- **Nên:** đi theo đội (mục 6). Mang đủ thuốc và thức ăn, ghi số liệu từng trận.
- **Nguồn:** log cục bộ `ktmbot-qa/dashboard/state/` ngày 25 và 26/12. **Trạng thái:** đo từ log bot thật với boss khác;
  phần hải tặc là suy ra.

### 6. Đi theo đội

- **Khi nào:** không đủ sức một mình thì rủ người cùng đi. Đội tối đa 6 người.
- **Nhận:** ai trong đội bấm cũng được. Server xét **mọi** thành viên: cùng map, đủ cấp, đủ uy danh, còn lượt, chưa giữ nhiệm vụ Hải
  Tặc. Một người không đạt thì không ai nhận. Đạt thì cả đội nhận **cùng một** hải tặc.
- **Ai đang giữ nhiệm vụ cũ** thì phải hủy trước (mất 1 lượt), không thì cả đội không nhận được.
- **Đánh:** hải tặc chết thì đồng đội cùng map, cách xác không quá 2000 và **còn sống** đều được tính. Chết trước đó thì không.
- **Thưởng nhiệm vụ không bị chia:** mỗi người tự về trả, mất lượt của mình, nhận đủ. Chỉ EXP của con quái bị chia: người đánh đòn
  cuối nhận phần đầy đủ, người khác 60%.
- **Đội không tan** khi qua cổng hoặc khi chết. Đội tan khi rời, thoát game, hoặc vào map cấm đội; 7 thành và 7 map hải tặc cấp 50
  đều cho phép đội.
- **Người chưa đủ điều kiện** (dưới cấp 50, thiếu uy danh, hết lượt) có mặt lúc nhận thì làm hỏng cả đội. Họ vào đội sau khi đã nhận
  thì vẫn giúp đánh được, nhưng không có nhiệm vụ nên chỉ được EXP của con quái.
- **Nguồn:** `P:211-262, 544-602, 662-800`; `MonsterDeadHelper.cs:698-788`; `KTTeamManager.cs:17`; `KPlayer_Events.cs:611-680, 855-858`;
  `KTLogic.cs:889-893`; `MapConfig/*/MapSetting.xml`. **Trạng thái:** theo source/config.

#### Bao nhiêu người thì đủ (nhóm cấp 50, 507.800 máu)

Đo từ log bot thật ngày 26/12: một bot cấp 47 gây 272–293 máu mỗi giây, một bot cấp 42 chỉ 107–111.

| Mỗi người gây | 1 người | 3 người | 4 người | 6 người |
|---|---|---|---|---|
| 280 máu mỗi giây | 36 phút | 11 phút | 8 phút | 5 phút |
| 110 máu mỗi giây | hơn 2 giờ | 30 phút | 21 phút | 14 phút |

- Đã trừ khoảng 45 máu hồi mỗi giây. Đây chỉ là thời gian hạ, **chưa tính sống sót**. Với 1.000–1.400 máu mỗi người, chưa chắc 4
  người trụ được 8 phút; đi đủ 6 người và mang đủ thuốc thì an toàn hơn.

#### Khi thua

- Thua một lần là đổi cách: thua một mình thì tìm đội; thua theo đội thì thêm người hoặc cả nhóm mạnh lên. Không đánh lại y như cũ (owner
  chốt 26/12/2026).

### 7. Trả và đổi thưởng

- Trả ở Bổ Đầu Hình Bộ ở bất kỳ thành nào trong 7 thành; cần **1 ô túi trống**. Không thưởng bạc.
- 300 Danh Bổ Lệnh (vật phẩm 489) đổi 1 Võ Lâm Mật Tịch sơ (490) hoặc 1 Tẩy Tủy Kinh sơ (492). Ở cấp 50–59 mỗi ngày
  tối đa 6 lệnh, tức khoảng 50 ngày mới đủ một lần đổi.
- **Nguồn:** `P:330-358, 631-666, 723-731`. **Trạng thái:** theo source/config.

### 8. Cần kiểm trên server thật

1. Máu hải tặc có giữ nguyên khi bot chết rồi quay lại không.
2. Sát thương thật mỗi đòn và tỉ lệ trúng của hải tặc lên bot cấp 50.
3. Lần bấm NPC đầu tiên có mở hội thoại không.
4. Hủy có đúng là mất một lượt, và số lượt còn lại NPC ghi có giảm đúng không.
5. Đội có thật sự còn nguyên khi cả nhóm qua cổng (code cho là có).
6. Hải tặc đánh ai khi có nhiều người, và vầng độc có trúng cả nhóm đứng gần không.
