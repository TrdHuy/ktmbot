# Agent instructions — ktmbot

Read `docs/architecture.md` and root EPIC [KiemTheMobile#25](https://github.com/TrdHuy/KiemTheMobile/issues/25) before modifying code. Use `TrdHuy/ktmcore` C++20 as the protocol/session/game-state library, not Godot/Unity or a C# bot runtime. Do not create server-side NPCs in place of real KPlayer bot accounts; start every bot at level 1. Keep folder/category dependencies one-way: orchestration parent may call child module, child must never depend back on its parent; folder parent may contain files. Do not hardcode policy, activity frequencies or resource budgets. Preserve evidence: build source+artifact SHA, QA commands, full expected/actual, clean teardown, and direct permalink on issue #25. Do not tick A1/A2/A3 until their entire checklist is met. Never log credentials or tokens; use QA isolated credentials. Prefer real ChatGPT workspace integration tests with GitHub Actions as an equally valid test environment where resources require it. 

Trước khi viết luật cho bot hoặc test gameplay phải đọc `docs/so-tay-cach-choi.md`. **Không được sửa file này, kể cả câu chữ, khi owner chưa đồng ý rõ ràng trước, giống `docs/architecture.md`.** Code không khớp sổ tay thì sửa code hoặc hỏi owner. Thấy game chạy khác sổ tay hoặc có cách chơi mới thì gửi owner bằng chứng và câu chữ đề xuất. Được đồng ý mới sửa, trong PR riêng, dẫn link lời đồng ý.

## Làm việc bằng subagent

Owner cho phép chủ động dùng subagent, tự chọn model và effort, không cần hỏi từng lần.

1. Chia mục tiêu thành việc nhỏ trước khi làm. Ghi rõ việc nào phụ thuộc việc nào, việc nào cần server 175.
2. Việc độc lập và đủ lớn thì giao subagent chạy song song. Việc vài phút thì tự làm.
3. Không ngồi chờ: khi test dài hay build đang chạy, làm việc khác không phụ thuộc vào nó.
4. Làm trước việc đang chặn nhiều việc khác nhất.
5. Test thẳng hành vi cần test từ mốc nạp sẵn. Lượt chơi dài chỉ chạy một lần ở cuối.
6. Mỗi sub sửa code có worktree, nhánh, PR nháp riêng và tiêu chí xong rõ ràng. Tối đa 3 sub sửa code cùng lúc,
   chỉ một sub được dùng server 175. File dùng chung do agent điều phối sửa.
7. Kẹt quá 30 phút hoặc hỏng 2 lần cùng kiểu: dừng, đổi cách, hoặc hỏi owner. Việc khác vẫn chạy tiếp.
8. Bắt đầu từ mức rẻ nhất đủ làm được:

   | Độ khó | Ví dụ | Model, effort |
   |---|---|---|
   | Dễ | tìm file, đọc log, chạy test, tài liệu | haiku, hoặc sonnet low |
   | Vừa | code theo mẫu có sẵn, viết test, dashboard | sonnet medium |
   | Khó | lỗi chưa rõ nguyên nhân, đồng bộ giao thức, phần dùng chung, review | opus high |

   Không dùng xhigh, max hoặc model đắt hơn opus nếu owner chưa đồng ý. Hỏng vì thiếu khả năng suy luận thì
   tăng một bậc; hỏng vì đề bài, server hay môi trường thì sửa đúng chỗ đó. Việc cùng loại đã chạy tốt thì
   lần sau thử giảm một bậc.
9. Giao việc kèm file, dòng code, kết luận đã biết và tiêu chí xong. Sub báo kết quả ngắn, không dán log dài.
   Việc nối tiếp thì dùng lại sub cũ. Ghi loại việc, model, effort, đạt hay hỏng và token để chọn cho lần sau.
10. Báo owner bằng bảng: việc nào xong, đang chạy, đang kẹt, ai làm, model và effort nào.
