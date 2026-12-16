/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>

#include "ssd1306.h"
#include "ssd1306_fonts.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

#define MAX_ADR  (0x57 << 1)

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/

/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */

volatile uint8_t max_int_geldi = 0;   // kesme bayrağı

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART2_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

static HAL_StatusTypeDef max_yaz(uint8_t reg, uint8_t deger)
{
  return HAL_I2C_Mem_Write(&hi2c1, MAX_ADR, reg, I2C_MEMADD_SIZE_8BIT, &deger, 1, 100);
}

static uint8_t i2c_hata = 0;   // bu turda herhangi bir okuma başarısız oldu mu?

static uint8_t max_oku(uint8_t reg)
{
  uint8_t deger = 0;
  if (HAL_I2C_Mem_Read(&hi2c1, MAX_ADR, reg, I2C_MEMADD_SIZE_8BIT, &deger, 1, 100) != HAL_OK)
    i2c_hata = 1;               // bir kez 1 olursa, biz sıfırlayana kadar 1 kalır
  return deger;
}

static void max_baslat(void)
{
  max_yaz(0x09, 0x40);   // reset düğmesi (bit 6)
  HAL_Delay(10);         // resetin bitmesini bekle
  max_yaz(0x08, 0x0F);   // FIFO: ortalama yok, rollover KAPALI, A_FULL = 17
  max_yaz(0x0A, 0x27);   // 4096 nA | 100 Hz | 411 us (18 bit)
  max_yaz(0x0C, 0x24);   // kırmızı LED ~7,2 mA
  max_yaz(0x0D, 0x24);   // IR LED ~7,2 mA
  max_yaz(0x04, 0x00);   // FIFO yazma işaretçisi
  max_yaz(0x05, 0x00);   // taşma sayacı
  max_yaz(0x06, 0x00);   // FIFO okuma işaretçisi
  max_yaz(0x02, 0x40);   // kesme: sadece PPG_RDY (her yeni örnekte)
  max_yaz(0x03, 0x00);   // sıcaklık kesmesi kapalı
  max_yaz(0x09, 0x03);   // MODE = 011: SpO2, ölçüm başlar
  max_oku(0x00);         // bekleyen kesmeleri temizle
  max_oku(0x01);
}

static void i2c_kurtar(void)
{
  HAL_I2C_DeInit(&hi2c1);                    // I2C birimini kapat

  __HAL_RCC_GPIOB_CLK_ENABLE();
  GPIO_InitTypeDef g = {0};
  g.Pin   = GPIO_PIN_8 | GPIO_PIN_9;         // PB8 = SCL, PB9 = SDA
  g.Mode  = GPIO_MODE_OUTPUT_OD;             // açık-drenaj: sadece aşağı çeker
  g.Pull  = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8 | GPIO_PIN_9, GPIO_PIN_SET);
  HAL_GPIO_Init(GPIOB, &g);

  for (int i = 0; i < 9; i++)                // en fazla 9 saat darbesi
  {
    if (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_9) == GPIO_PIN_SET) break;  // SDA bırakıldı
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_RESET);   // SCL aşağı
    HAL_Delay(1);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_SET);     // SCL yukarı
    HAL_Delay(1);
  }

  // STOP: SCL yukarıdayken SDA aşağıdan yukarıya
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_RESET);
  HAL_Delay(1);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_SET);
  HAL_Delay(1);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_SET);
  HAL_Delay(1);

  MX_I2C1_Init();                            // I2C birimini yeniden kur
}


// --- Adım 21: 0,5–5 Hz bant geçiren filtre (2 biquad) ---
// Katsayılar: butter(2,[0.5 5]/50) -> zp2sos, fs = 100 Hz
typedef struct {
  float b0, b1, b2;   // giriş katsayıları
  float a1, a2;       // geri besleme katsayıları (a0 = 1)
  float z1, z2;       // filtrenin hafızası
} biquad_t;

static biquad_t bant[2] = {
  { 0.016581931669f, 0.033163863339f, 0.016581931669f, -1.628850768574f, 0.699463477647f, 0.0f, 0.0f },
  { 1.0f,            -2.0f,            1.0f,            -1.957389039543f, 0.958531685183f, 0.0f, 0.0f },
};

// Direct Form II Transposed: float ile sayısal olarak sağlam yapı
static float biquad_isle(biquad_t *f, float x)
{
  float y = f->b0 * x + f->z1;
  f->z1   = f->b1 * x - f->a1 * y + f->z2;
  f->z2   = f->b2 * x - f->a2 * y;
  return y;
}

// --- Adım 21b: tepe bulma + medyan BPM ---
#define KILIT      33     // iki tepe arası en az 330 ms (en fazla ~180 BPM)
#define ARALIK_MAX 150    // en fazla 1,5 s (en az 40 BPM)
#define N_MED      8      // son 8 aralığın medyanı

static float    y_1 = 0.0f, y_2 = 0.0f;  // önceki iki filtreli örnek
static uint32_t ornek_no = 0;            // kaçıncı örnek (100 Hz)
static uint32_t son_tepe = 0;            // son tepenin örnek numarası
static uint8_t  tepe_var = 0;            // en az bir tepe bulundu mu
static float    tepe_ort = 0.0f;         // son tepelerin ortalama yüksekliği
static float    esik = 0.0f;             // tepe sayılması için en düşük değer
static uint16_t aralik[N_MED];           // son aralıklar (örnek sayısı)
static uint8_t  aralik_say = 0;          // kaç aralık birikti
static uint8_t  aralik_yer = 0;          // sıradaki aralığın kutusu
static uint16_t bpm = 0;                 // 0 = henüz hesaplanmadı

// Aralıkları kopyala, küçükten büyüğe sırala, ortadakini döndür
static uint16_t medyan_bul(void)
{
  uint16_t s[N_MED];
  for (uint8_t i = 0; i < aralik_say; i++) s[i] = aralik[i];
  for (uint8_t i = 1; i < aralik_say; i++)        // eklemeli sıralama
  {
    uint16_t v = s[i];
    int8_t j = i - 1;
    while (j >= 0 && s[j] > v) { s[j + 1] = s[j]; j--; }
    s[j + 1] = v;
  }
  if (aralik_say % 2) return s[aralik_say / 2];
  return (s[aralik_say / 2 - 1] + s[aralik_say / 2]) / 2;
}

// Her filtreli örnekte bir kez çağrılır
static void tepe_ara(float y)
{
  ornek_no++;
  // y_1 tepe mi? Öncekinden büyük, sonrakinden küçük değil, eşiğin üstünde
  if (ornek_no > 200 && y_1 > y_2 && y_1 >= y && y_1 > esik && y_1 > 0.0f)
  {
    uint32_t t = ornek_no - 1;                     // tepe bir önceki örnekteydi
    if (!tepe_var || (t - son_tepe) >= KILIT)
    {
      if (tepe_var)
      {
        uint32_t a = t - son_tepe;
        if (a <= ARALIK_MAX)                       // 40 BPM'den yavaşsa sayma
        {
          aralik[aralik_yer] = (uint16_t)a;
          aralik_yer = (aralik_yer + 1) % N_MED;   // halka tampon
          if (aralik_say < N_MED) aralik_say++;
          if (aralik_say >= 4) bpm = (uint16_t)(6000 / medyan_bul());
        }
      }
      son_tepe = t;
      tepe_var = 1;
      float h = (tepe_ort > 0.0f && y_1 > 2.0f * tepe_ort) ? 2.0f * tepe_ort : y_1;
      tepe_ort = (tepe_ort == 0.0f) ? h : 0.75f * tepe_ort + 0.25f * h;
      esik = 0.4f * tepe_ort;
    }
  }
  if (tepe_var && (ornek_no - son_tepe) > ARALIK_MAX) esik *= 0.98f;  // tepe yoksa eşik düşsün
  y_2 = y_1;
  y_1 = y;
}


// --- Adım 21c: parmak algılama, sıfırlama, güvenlik ağı ---
#define PARMAK_ESIK  50000   // IR bunun altındaysa parmak yok (parmakla ~130.000, boşta ~1.200)

// Parmak çekilince filtreyi ve tepe bulucuyu baştan başlat
static void olcum_sifirla(void)
{
  for (uint8_t i = 0; i < 2; i++) { bant[i].z1 = 0.0f; bant[i].z2 = 0.0f; }
  y_1 = 0.0f;  y_2 = 0.0f;
  ornek_no = 0;  son_tepe = 0;  tepe_var = 0;
  tepe_ort = 0.0f;  esik = 0.0f;
  aralik_say = 0;  aralik_yer = 0;
  bpm = 0;
}

// Güvenlik ağı: her FIFO kutusundan en son okunan değer
static uint32_t eski_k[32], eski_ir[32];
static uint32_t son_k = 0, son_ir = 0;   // son sağlam örnek
static uint16_t bozuk_sayac = 0;         // kaç örnek değiştirildi


/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_USART2_UART_Init();
  /* USER CODE BEGIN 2 */
  char msg[40];
  int n;
  uint8_t bulunan = 0;

  HAL_UART_Transmit(&huart2, (uint8_t*)"I2C taramasi basliyor...\r\n",
                    strlen("I2C taramasi basliyor...\r\n"), 100);

  for (uint8_t adr = 1; adr < 128; adr++)
  {
    if (HAL_I2C_IsDeviceReady(&hi2c1, adr << 1, 1, 10) == HAL_OK)
    {
      n = snprintf(msg, sizeof(msg), "Cihaz bulundu: 0x%02X\r\n", adr);
      HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);
      bulunan++;
    }
  }

  n = snprintf(msg, sizeof(msg), "Tarama bitti, %d cihaz\r\n", bulunan);
  HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);

  // --- Adım 18: MAX30102 Part ID ---
  uint8_t part_id = 0;
  HAL_StatusTypeDef durum = HAL_I2C_Mem_Read(&hi2c1, 0x57 << 1, 0xFF,
                               I2C_MEMADD_SIZE_8BIT, &part_id, 1, 100);
  n = snprintf(msg, sizeof(msg), "Part ID: 0x%02X (durum %d)\r\n", part_id, durum);
  HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);

  // --- Adım 19, 1. parça: sensörü ayarla ve doğrula ---
  max_baslat();

  uint8_t regs[] = {0x08, 0x09, 0x0A, 0x0C, 0x0D};
  for (int i = 0; i < 5; i++)
  {
    n = snprintf(msg, sizeof(msg), "Reg 0x%02X = 0x%02X\r\n", regs[i], max_oku(regs[i]));
    HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);
  }

  uint8_t wr1 = max_oku(0x04);
  HAL_Delay(100);
  uint8_t wr2 = max_oku(0x04);
  n = snprintf(msg, sizeof(msg), "FIFO WR: %d -> %d\r\n", wr1, wr2);
  HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);

  	  //////////////////////////////////////////////////

  ssd1306_Init();

  ssd1306_Fill(Black);
  ssd1306_SetCursor(2, 0);
  ssd1306_WriteString("OLED", Font_11x18, White);
  ssd1306_SetCursor(2, 24);
  ssd1306_WriteString("Pulsemetre", Font_11x18, White);
  ssd1306_SetCursor(2, 50);
  ssd1306_WriteString("<3", Font_7x10, White);

  ssd1306_UpdateScreen();
  //uint32_t sayac = 0;

  uint32_t son_okuma = HAL_GetTick();   // son FIFO okumasının zamanı (ms)


  float ir_ofs = 0.0f;      // ilk IR değeri: DC'yi kabaca çıkarmak için
  uint8_t ofs_alindi = 0;

  uint8_t  parmak_sure = 0;   // parmak kaç örnektir sensörde (255'te durur)
  uint32_t son_ekran = 0;     // son ekran güncellemesinin zamanı (ms)

  /* USER CODE END 2 */

  /* Initialize leds */
  BSP_LED_Init(LED_GREEN);

  /* Initialize USER push-button, will be used to trigger an interrupt each time it's pressed.*/
  BSP_PB_Init(BUTTON_USER, BUTTON_MODE_EXTI);

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
	  //BSP_LED_Toggle(LED_GREEN);
	  //HAL_Delay(1000);

	  // sayac++;

	  // ssd1306_Fill(Black);
	  // ssd1306_SetCursor(2, 0);
	  // ssd1306_WriteString("Pulsemetre v0.1", Font_7x10, White);

	  //   n = snprintf(msg, sizeof(msg), "%lu", sayac);
	  // ssd1306_SetCursor(2, 24);
	  // ssd1306_WriteString(msg, Font_16x26, White);

	  // ssd1306_UpdateScreen();
	//    HAL_UART_Transmit(&huart2, (uint8_t *)"merhaba\r\n", 9, 100);

	    // --- Adım 19, 2. parça: FIFO'yu oku, UART'tan gönder ---


	    // --- Adım 20: sensör haber verince oku (200 ms yedek) ---
	    uint8_t zaman_asimi = (HAL_GetTick() - son_okuma) > 200;
	    uint8_t pin_asagi = (HAL_GPIO_ReadPin(MAX_INT_GPIO_Port, MAX_INT_Pin) == GPIO_PIN_RESET);
	    if (max_int_geldi == 0 && !pin_asagi && !zaman_asimi)
	    {
	      continue;                              // veri yok: I2C'ye dokunma
	    }

	    max_int_geldi = 0;
	    son_okuma = HAL_GetTick();

	    i2c_hata = 0;
	    max_oku(0x00);                           // önce kesmeyi temizle
	    max_oku(0x01);
	    uint8_t wr  = max_oku(0x04);
	    uint8_t ovf = max_oku(0x05);
	    uint8_t rd  = max_oku(0x06);

	    if (i2c_hata)
	    {
	      HAL_UART_Transmit(&huart2, (uint8_t*)"I2C HATA\r\n", 10, 100);
	      i2c_kurtar();
	      max_int_geldi = 1;                     // hemen tekrar dene
	      continue;
	    }

	    uint8_t adet = (wr - rd) & 0x1F;         // bekleyen örnek sayısı
	    if (adet == 0 && ovf != 0)               // kuyruk tamamen dolmuş
	    {
	      n = snprintf(msg, sizeof(msg), "TASMA %d\r\n", ovf);
	      HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);
	      adet = 32;
	    }



	    for (uint8_t k = 0; k < adet; k++)
	    {
	      uint8_t b[6];                          // 3 bayt kırmızı + 3 bayt IR
	      if (HAL_I2C_Mem_Read(&hi2c1, MAX_ADR, 0x07, I2C_MEMADD_SIZE_8BIT, b, 6, 100) != HAL_OK)
	      {
	        i2c_hata = 1;                        // kuyruk boşalmadı: sessiz kalma
	        break;
	      }

	      uint32_t kirmizi = (((uint32_t)b[0] << 16) | ((uint32_t)b[1] << 8) | b[2]) & 0x3FFFF;
	      uint32_t ir      = (((uint32_t)b[3] << 16) | ((uint32_t)b[4] << 8) | b[5]) & 0x3FFFF;

	      // Adım 21c: güvenlik ağı
	      uint8_t yuva = (rd + k) & 0x1F;               // bu örneğin FIFO kutusu
	      uint8_t bozuk = (kirmizi == eski_k[yuva] && ir == eski_ir[yuva])
	                      || kirmizi == 0x3FFFF || ir == 0x3FFFF;
	      eski_k[yuva]  = kirmizi;
	      eski_ir[yuva] = ir;
	      if (bozuk) { kirmizi = son_k; ir = son_ir; bozuk_sayac++; }
	      son_k  = kirmizi;
	      son_ir = ir;

	      // Adım 21c: parmak var mı?
	      if (ir > PARMAK_ESIK)
	      {
	        if (parmak_sure < 255) parmak_sure++;
	      }
	      else
	      {
	        if (parmak_sure > 0) olcum_sifirla();      // parmak az önce çekildi
	        parmak_sure = 0;
	        ofs_alindi = 0;
	      }

	      // Adım 21a/b: parmak 1 s'dir yerindeyse filtrele, tepe ara
	      float y = 0.0f;
	      if (parmak_sure >= 100)
	      {
	        if (!ofs_alindi) { ir_ofs = (float)ir; ofs_alindi = 1; }
	        float x = -((float)ir - ir_ofs);           // atım çukuru -> tepe
	        y = biquad_isle(&bant[1], biquad_isle(&bant[0], x));
	        tepe_ara(y);
	      }

	      n = snprintf(msg, sizeof(msg), "%lu,%lu,%ld,%u,%u\r\n",
	                   kirmizi, ir, (long)y, (unsigned)bpm, (unsigned)bozuk_sayac);

	      HAL_UART_Transmit(&huart2, (uint8_t*)msg, n, 100);
	    }

	    if (i2c_hata)
	    {
	      HAL_UART_Transmit(&huart2, (uint8_t*)"I2C HATA (FIFO)\r\n", 17, 100);
	      i2c_kurtar();
	      max_int_geldi = 1;                     // kalan örnekleri hemen oku
	    }

	    // --- Adım 21c: ekran, saniyede en fazla 2 kez ---
	    if (HAL_GetTick() - son_ekran >= 500)
	    {
	      son_ekran = HAL_GetTick();
	      ssd1306_Fill(Black);
	      ssd1306_SetCursor(0, 0);
	      ssd1306_WriteString("NABIZ", Font_7x10, White);
	      ssd1306_SetCursor(0, 22);
	      if (bpm == 0)
	      {
	        ssd1306_WriteString("--", Font_16x26, White);
	        ssd1306_SetCursor(0, 54);
	        ssd1306_WriteString(parmak_sure == 0 ? "Parmagi koy" : "Olculuyor...", Font_7x10, White);
	      }
	      else
	      {
	        n = snprintf(msg, sizeof(msg), "%u", (unsigned)bpm);
	        ssd1306_WriteString(msg, Font_16x26, White);
	        ssd1306_SetCursor(56, 30);
	        ssd1306_WriteString("BPM", Font_11x18, White);
	      }
	      ssd1306_UpdateScreen();
	    }
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 10;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV7;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x10D19CE4;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  huart2.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart2.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin : MAX_INT_Pin */
  GPIO_InitStruct.Pin = MAX_INT_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(MAX_INT_GPIO_Port, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(MAX_INT_EXTI_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(MAX_INT_EXTI_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == MAX_INT_Pin)
  {
    max_int_geldi = 1;   // sadece bayrak; okuma ana döngüde
  }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
