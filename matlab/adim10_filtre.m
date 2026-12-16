%% 1) Veriyi oku
clear; clc; close all;
fs = 100;   % örnekleme frekansı (Hz)
veri = readmatrix('ppg_kayit_1512_ver3.csv', 'NumHeaderLines', 1);
kirmizi_tum = veri(:,1);   % 1. sütun: kırmızı LED
ir_tum      = veri(:,2);   % 2. sütun: IR LED
fprintf('%d ornek = %.1f s\n', length(ir_tum), length(ir_tum)/fs);


%% 2) Ham kaydın tamamı
figure;
plot(ir_tum); hold on;
xline(2100, 'g', 'baslangic');
xline(7360, 'r', 'bitis');
xlabel('Ornek no'); ylabel('IR (ham)'); title('Ham IR kaydi (ver3)');


%% 3) Temiz parça
ir = ir_tum(2100:7360);
t  = (0:length(ir)-1) / fs;   % saniye cinsinden zaman
figure; plot(t, ir);
xlabel('Zaman (s)'); ylabel('IR (ham)'); title('Temiz parca (52.6 s)');

%% 4) Filtreyi tasarla
[z, p, k] = butter(2, [0.5 5] / (fs/2), 'bandpass');
sos = zp2sos(z, p, k);

[h, f] = freqz(sos, 4096, fs);
figure;
plot(f, 20*log10(abs(h))); grid on;
xlim([0 10]); ylim([-40 5]);
xline([0.5 5], 'r--');
xlabel('Frekans (Hz)'); ylabel('Kazanc (dB)'); title('Filtrenin frekans yaniti');

%% 5) Filtrele
x = -(ir - ir(1));   % ilk değeri çıkar, ters çevir
y = sosfilt(sos, x);

figure;
subplot(2,1,1); plot(t, x);
title('Filtre oncesi (ters cevrilmis)'); ylabel('IR');
subplot(2,1,2); plot(t, y);
title('Filtre sonrasi (0.5-5 Hz)'); ylabel('IR'); xlabel('Zaman (s)');

%% 6) Tepeleri bul
[pk, loc] = findpeaks(y, 'MinPeakDistance', 0.33*fs, 'MinPeakProminence', 200);
ilk = t(loc) >= 2;            % ilk 2 s: filtre oturuyor
pk = pk(ilk); loc = loc(ilk);

figure;
plot(t, y); hold on;
plot(t(loc), pk, 'rv', 'MarkerFaceColor', 'r');
xlabel('Zaman (s)'); ylabel('IR (filtreli)');
title(sprintf('%d tepe bulundu', length(loc)));

%% 7) BPM
aralik    = diff(loc) / fs;   % ardışık iki tepe arası süre (s)
bpm_anlik = 60 ./ aralik;     % her atım için BPM
fprintf('Tepe sayisi: %d\n', length(loc));
fprintf('BPM (ortalama aralik): %.1f\n', 60 / mean(aralik));
fprintf('BPM (medyan): %.1f\n', median(bpm_anlik));

figure;
plot(t(loc(2:end)), bpm_anlik, 'o-'); hold on;
yline(median(bpm_anlik), 'g--', 'medyan');
xlabel('Zaman (s)'); ylabel('BPM'); title('Atim atim nabiz');