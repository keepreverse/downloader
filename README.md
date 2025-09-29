# downloader

Утилита на C++17 для параллельного скачивания по HTTP/HTTPS с поточным сохранением на диск и безопасным формированием имён файлов.

- Одно соединение на файл (без keep-alive).
- Поддержка `Content-Length`, `Transfer-Encoding: chunked`, чтение до закрытия соединения.
- Имя из `Content-Disposition: attachment; filename=...`, иначе — хвост URL; санитизация, защита от коллизий `name(1).ext`.
- Ошибки (`HTTP != 200`) логируются, файл не создаётся.
- Логи с миллисекундами: старт/аргументы, начало/конец каждой загрузки, коды ошибок, завершение.
- **HTTPS без проверки сертификатов** (только для доверенных источников; так требует ТЗ).

---

## Зависимости (версии и ссылки)

- **CMake** ≥ 3.16 — <https://cmake.org/>
- **Компилятор C++17** — MSVC 2019+/VS2022, GCC ≥ 9, Clang ≥ 10
- **Boost** ≥ 1.75 (Asio — header-only) — <https://www.boost.org/>
- **OpenSSL** ≥ 1.1.1 или 3.x — <https://www.openssl.org/>
- (Windows) **vcpkg** (для удобной установки зависимостей) — <https://github.com/microsoft/vcpkg>

---

## Сборка

### Windows (MSVC + vcpkg)

```powershell
# Установка зависимостей
vcpkg install openssl:x64-windows boost:x64-windows

# Конфигурация (Release)
cmake -S . -B build -G "Visual Studio 17 2022" ^
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake ^
  -DVCPKG_TARGET_TRIPLET=x64-windows ^
  -DCMAKE_BUILD_TYPE=Release

# Сборка
cmake --build build --config Release -j
```

Исполняемый файл: `build\Release\downloader.exe`.

### Linux (Fedora / Debian-семейство)

**Fedora:**
```bash
sudo dnf groupinstall -y "Development Tools"
sudo dnf install -y cmake gcc-c++ openssl-devel boost-devel
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

**Debian/Ubuntu:**
```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake libssl-dev libboost-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Исполняемый файл: `build/downloader`.

---

## Запуск

```text
downloader <file_with_urls> <output_dir> <threads>
```

Пример:
```bash
downloader urls.txt output 4
```

Параметры:
- `<file_with_urls>` — путь к файлу со списком URL (по одному в строке).
- `<output_dir>` — каталог для сохранения (создаётся автоматически).
- `<threads>` — количество параллельных загрузок: 1..999.

### Формат входного файла с URL
- Кодировка UTF-8, один URL в строке.
- Разделители строк `CRLF` или `LF` — допускаются.
- Последняя строка может заканчиваться разделителем.
- Пробелов внутри самих строк нет (по ТЗ).

---

## Правила именования выходных файлов

1. Если есть `Content-Disposition: attachment; filename=...` — используем это имя.
2. Иначе — берётся последний сегмент пути URL (если пусто — используется дефолтное имя).
3. Невалидные символы заменяются `_`, зарезервированные имена Windows корректируются.
4. При коллизиях добавляются суффиксы `(1)`, `(2)` … (потокобезопасно).

---

## Логи (пример)

```
[2025-09-26 17:47:02.630] [INFO] Начало загрузки: https://example.org/file.bin
[2025-09-26 17:47:04.894] [INFO] Окончание загрузки: https://example.org/file.bin -> file.bin
[2025-09-26 17:47:13.638] [ERROR] HTTP 404 для URL: https://example.org/missing
```

---

## Ограничения и заметки

- **Редиректы (3xx) не обрабатываются** (осознанно, по ТЗ).
- **Каждая загрузка — новое соединение** (без оптимизаций keep-alive).
- **HTTPS без валидации сертификатов** — для лабораторного/доверенного окружения.
- Потребление памяти не зависит от размера файлов (потоковая запись на диск).

---

## Быстрый локальный стресс-тест (опционально)

Поднять локальный сервер на 127.0.0.1:8000 и сформировать `urls.txt` на 900 строк можно так (Fedora):

```bash
# 300 файлов
mkdir -p wwwroot
python3 - << 'PY'
import os,random
os.makedirs('wwwroot', exist_ok=True)
for i in range(1,301):
    with open(f'wwwroot/file_{i}.bin','wb') as f:
        f.write(os.urandom(4096))
PY

# сервер (8 воркеров)
python3 -m pip install --user "uvicorn[standard]" starlette
python3 -m uvicorn app:app --host 127.0.0.1 --port 8000 --workers 8 --log-level warning
```

`app.py`:
```python
from starlette.applications import Starlette
from starlette.staticfiles import StaticFiles
app = Starlette()
app.mount("/", StaticFiles(directory="wwwroot"), name="static")
```

Генерация `urls.txt` на 900 строк и запуск клиента:
```bash
for r in 1 2 3; do for i in $(seq 1 300); do echo "http://127.0.0.1:8000/file_${i}.bin"; done; done > urls.txt
./build/downloader urls.txt output 128
```

---

## Лицензия

MIT
