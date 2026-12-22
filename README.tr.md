# slowport

**Hızlı USB diskin onda bir hızla mı çalışıyor? Windows söylemez. slowport söyler, neyi değiştireceğini de.**

[English](README.md) · [İndir](https://github.com/z00mggwp/slowport/releases/latest/download/slowport.exe) (tek küçük dosya, Windows 10 ve 11)

![Taşınabilir SSD kablosu yüzünden, yedek disk ise yuvası yüzünden yavaş çalışıyor](docs/window-tr.png)

USB 3 disk her yuvada ve her kabloyla çalışır ama her zaman USB 3 hızında değil. Eski bir hub'ın arkasında, yanlış yuvada ya da şarj kablosunda USB 2'ye düşer ve kopyalama on kat uzun sürer. Ekranda hiçbir şey bunu söylemez.

slowport her aygıtın yapabildiğini yaptığıyla karşılaştırır ve freni bulur: yuva mı, hub mı, kablo mu. Bir şey takıp çıkarınca pencere kendiliğinden değişir. *Windows ile başlat ve beni uyar* açıkken yavaş çalışan bir şey taktığında haber verir.

Kurulum, yönetici izni, sürücü ve internet istemez. Yalnızca okur.

## Neyi yapamaz

- **Bağlantının hızını gösterir, diskin hızını değil.**
- USB-C kabloların içindeki çipi okumaz. Kötü kabloyu, yuva ve aygıt sağlamken geriye kalan sebep olarak bulur.
- 20 ve 40 Gbit/s, 10 olarak görünür.

**Bu ilk sürüm.** Kurallar kayıtlı yanıtlarla test edildi, okuma ise USB 2 hub'ları olan gerçek bir bilgisayarda denendi. USB 3'lü bir bilgisayarda denenmedi. Seninkinde yanılıyorsa `slowport --json` çıktısıyla [bildir](https://github.com/z00mggwp/slowport/issues).
