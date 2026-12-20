# Модуль 5, задание 1: модуль ядра Linux "Hello World"

## Что сделано

- Написан загружаемый модуль ядра `hello.c` для текущей версии ядра Ubuntu.
- При загрузке (`insmod`) модуль пишет в журнал ядра `Hello, World!`, при выгрузке (`rmmod`) пишет `Goodbye, World!`.
- Изменено описание модуля (`MODULE_DESCRIPTION`), добавлен автор (`MODULE_AUTHOR`) и версия (`MODULE_VERSION`).
- Придумана собственная лицензия **Student Free License (SFL)**. Её текст лежит в файле `LICENSE`, а имя указано в `MODULE_LICENSE`.
- Написан `Makefile`, который собирает модуль под ядро, запущенное в системе (`uname -r`).

Так как `Student Free License` не входит в список лицензий, известных ядру, при загрузке модуля ядро пометит себя как "tainted" и напишет в `dmesg` предупреждение о лицензии. Это ожидаемое поведение, на работу модуля оно не влияет.

## Окружение

- ОС: Ubuntu
- Версия ядра: 7.0.0-44-generic

## Сборка

```bash
make
```

В каталоге появится файл `hello.ko`.

## Проверка работоспособности

```bash
uname -r
modinfo hello.ko
sudo insmod hello.ko
lsmod | grep hello
sudo dmesg | tail
sudo rmmod hello
sudo dmesg | tail
make clean
```

Ожидаемый результат:

- `modinfo` показывает автора, описание, версию и лицензию.
- После `insmod` в `dmesg` появляется строка `hello: Hello, World! Module loaded.`
- `lsmod | grep hello` показывает загруженный модуль.
- После `rmmod` в `dmesg` появляется строка `hello: Goodbye, World! Module unloaded.`

## Скриншоты

### Версия ядра и сборка
![make](screenshots/01_make.png)

### modinfo
![modinfo](screenshots/02_modinfo.png)

### Загрузка модуля
![insmod](screenshots/03_insmod.png)

### Выгрузка модуля
![rmmod](screenshots/04_rmmod.png)


