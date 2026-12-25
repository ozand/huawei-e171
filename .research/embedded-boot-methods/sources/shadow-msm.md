# Shadow-MSM — Final Hardware Verification

- Автор: проект Shadow-MSM. Доступ: 2026-12-13, прямой запрос к опубликованному Markdown на закреплённом коммите.
- URL: https://github.com/Flashbang-Time/Shadow-MSM/blob/8e416f179847dbee8943fbeae496f2d43435e2c7/outputs/FINAL_HARDWARE_VERIFICATION_20260810.md
- Полнота: partial, выдержки из отчёта; физический тест автора не повторялся.

> Console: bidirectional `ttySHM0` through the bounded resident USB bridge
>
> Interactive shell: static BusyBox 1.36.1 `ash`, with detach and reattach

Раздел microSD сообщает об идентификации карты, чтении блоков и монтировании. Фрагмент опубликованного журнала: `mmc0: new SDXC card at address aaaa`, `mmcblk0: p1`.
