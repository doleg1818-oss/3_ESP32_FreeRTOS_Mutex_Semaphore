#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>

#include "esp_mesh.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "esp_log.h"
#include "portmacro.h"
#include "inttypes.h" 

#include "esp_system.h"
#include "string.h"
#include "sdkconfig.h"
#include "esp_cpu.h"

#include "freertos/semphr.h"

#define HOLDER_TASK_STACK_SIZE			2048
#define HOLDER_TASK_PRIORITY			5		 
//#define MUTEX_HOLD_TIME_MS				2000U
static const uint32_t MUTEX_HOLD_TIME_MS = 2000U;

#define WAITER_TASK_STACK_SIZE			2048
#define WAITER_TASK_PRIORITY			5
//#define MUTEX_WAIT_TIMEOUT_MS			500U
static const uint32_t  MUTEX_WAIT_TIMEOUT_MS = 500U;

//#define MUTEX_RETRY_DELAY_MS 			100U	
static const uint32_t MUTEX_RETRY_DELAY_MS = 100U;	

static const uint32_t MUTEX_MAX_APPEMPTS = 5U;

#define CONTROLLER_TASK_STACK_SIZE		3073
#define CONTROLLER_TASK_PRIORITY		8

#define TEST_CORE						1

#define HOLDER_MUTEX_ACQUIRED_BIT		(1UL << 0)
#define HOLDER_FINISHED_BIT				(1UL << 1)
#define WAITER_FINISHED_BIT				(1UL << 2)

#define ALL_FINISHED_BITS (HOLDER_FINISHED_BIT | WAITER_FINISHED_BIT)

static const char *TAG = "MUTEX TIMEOUT";

static SemaphoreHandle_t resource_mutex = NULL;

static TaskHandle_t mutex_timeout_controller_task_handle = NULL;
static TaskHandle_t holder_task_handle = NULL;
static TaskHandle_t waiter_task_handle = NULL;


static uint32_t ticks_to_ms(TickType_t ticks)
{
	return (uint32_t) (((uint64_t)ticks * 1000LL)/configTICK_RATE_HZ);
}

static void mutex_holder_task(void *parameters)
{
	static const char *TAG = "MUTEX_HOLDER";
	
	ESP_LOGI(TAG, "Created and waiting notify for start");
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  	// waiting..
	ESP_LOGI(TAG, "Started");
	
	BaseType_t status = xSemaphoreTake(resource_mutex, portMAX_DELAY);
	if(status != pdTRUE)
	{
		ESP_LOGE(TAG, "Failed to take mutex");
		xTaskNotify(mutex_timeout_controller_task_handle, HOLDER_FINISHED_BIT, eSetBits);
		vTaskDelete(NULL);		
	}
	ESP_LOGI(TAG, "Mutex acquired, holding for %" PRIu32 "ms", MUTEX_HOLD_TIME_MS);
	
	// Seay mutex_timeout_controller_task that mutex acquired, after that mutex_timeout_controller_task run waiter
	xTaskNotify(mutex_timeout_controller_task_handle, HOLDER_MUTEX_ACQUIRED_BIT, eSetBits);
	
	// In tral case, take mutex long time not neaded
	vTaskDelay(pdMS_TO_TICKS(MUTEX_HOLD_TIME_MS));  // Hold the MUTEC 2000 mSec
	ESP_LOGI(TAG, "Giving mutex");
	status = xSemaphoreGive(resource_mutex);
	if(status != pdTRUE )
	{
		ESP_LOGE(TAG, "Failed to Give mutex");
	}
	else {
		ESP_LOGI(TAG, "Mutex released");
	}
	
	xTaskNotify(mutex_timeout_controller_task_handle, HOLDER_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
}

static void mutex_waiter_task(void *parameters)
{
	static const char *TAG = "WAITER TASK";
	
	ESP_LOGI(TAG, "Created mutex_waiter_task");
	
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	
	ESP_LOGI(TAG, "Started");
	
	bool mutex_acquired = false;
	for(uint32_t attempt = 1; attempt <= MUTEX_MAX_APPEMPTS; attempt++)
	{
		ESP_LOGI(TAG, "Attempt %" PRIu32
			": waiting maximum %" PRIu32 "ms",
			attempt, MUTEX_WAIT_TIMEOUT_MS);
			
		TickType_t start_ticks = xTaskGetTickCount();
		
		BaseType_t status = xSemaphoreTake(resource_mutex, pdMS_TO_TICKS(MUTEX_WAIT_TIMEOUT_MS));
		
		TickType_t elapsed_ticks = xTaskGetTickCount() - start_ticks;
		uint32_t elspsed_ms = ticks_to_ms(elapsed_ticks);
		
		if(status == pdTRUE)
		{
			mutex_acquired = true;
			
			ESP_LOGI(TAG, "Mutex acquired on attempt %" PRIu32
			" after %" PRIu32 " ms",
			attempt,
			elspsed_ms);
			
			// Critical section
			ESP_LOGI(TAG, "Working with protected resource");
			vTaskDelay(pdMS_TO_TICKS(100));
			
			BaseType_t give_status = xSemaphoreGive(resource_mutex);
			if(give_status == pdTRUE)
			{
				ESP_LOGI(TAG, "Mutex released");				
			}
			else 
			{
				ESP_LOGE(TAG, "Failed to release mutex");
			}
			break;
		}
		ESP_LOGW(TAG, "Timeout on attempt %" PRIu32 
			" after %" PRIu32 " ms",
			attempt, elspsed_ms);
			vTaskDelay(pdMS_TO_TICKS(MUTEX_RETRY_DELAY_MS));
	}
	
	if(!mutex_acquired)
	{
		ESP_LOGE(TAG, "Mutex was not acquired aftwe %" PRIu32
			" attempts",
			MUTEX_MAX_APPEMPTS);
	}
	xTaskNotify(mutex_timeout_controller_task_handle, WAITER_FINISHED_BIT, eSetBits);
	vTaskDelete(NULL);
	
}

static void mutex_timeout_controller_task(void *parameters)
{
	static const char *TAG = "MUTEX CONTROLLER";
	
	resource_mutex = xSemaphoreCreateMutex();
	if(resource_mutex == NULL)
	{
		ESP_LOGI(TAG, "Failed to create resource_mutex");
		mutex_timeout_controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	ESP_LOGI(TAG, "Mutex created");
	
	
	BaseType_t status = xTaskCreatePinnedToCore(mutex_holder_task, "mutex_holder_task", HOLDER_TASK_STACK_SIZE, NULL, HOLDER_TASK_PRIORITY, &holder_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create controller_task_handle");
		
		vSemaphoreDelete(resource_mutex);
		resource_mutex = NULL;
		
		mutex_timeout_controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
		
	status = xTaskCreatePinnedToCore(mutex_waiter_task, "mutex_waiter_task", WAITER_TASK_STACK_SIZE, NULL, WAITER_TASK_PRIORITY, &waiter_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failed create mutex_waiter_task");
		
		vTaskDelete(holder_task_handle);
		holder_task_handle = NULL;
		
		vSemaphoreDelete(resource_mutex);
		resource_mutex = NULL;
		
		mutex_timeout_controller_task_handle = NULL;
		vTaskDelete(NULL);
	}
	
	// First run mutex_holder_task
	ESP_LOGI(TAG, "Starting mutex_holder_task");
	xTaskNotifyGive(holder_task_handle);
	
	// Waiting confirmaition that mutex_holder_task takes resource_mutex
	uint32_t notification_bits = 0;
	xTaskNotifyWait(0, HOLDER_MUTEX_ACQUIRED_BIT, &notification_bits, portMAX_DELAY);
	if((notification_bits & HOLDER_MUTEX_ACQUIRED_BIT) == 0)
	{
		ESP_LOGE(TAG, "Holder did not report mutex acquisition");
	}
	
	// New run mutex_waiter_task when resource_mutex is taken
	ESP_LOGI(TAG, "Starting waiter task");
	xTaskNotifyGive(waiter_task_handle);
	
	uint32_t finished_bits = 0;
	while ((finished_bits & ALL_FINISHED_BITS) != ALL_FINISHED_BITS)
	{
		uint32_t received_bits = 0;
		xTaskNotifyWait( 0, UINT32_MAX, &received_bits, portMAX_DELAY);
		finished_bits |= received_bits;
	}
	
	ESP_LOGI(TAG, "Mutex timeout test finished");
	
	holder_task_handle = NULL;
	waiter_task_handle = NULL;
	
	vSemaphoreDelete(resource_mutex);
	resource_mutex = NULL;
	
	mutex_timeout_controller_task_handle = NULL;
	vTaskDelete(NULL);
}


void app_main(void)
{
	ESP_LOGI(TAG, "Aplication started");

	BaseType_t status = xTaskCreatePinnedToCore(mutex_timeout_controller_task, "mutex_timeout_controller_task", CONTROLLER_TASK_STACK_SIZE, NULL, CONTROLLER_TASK_PRIORITY, &mutex_timeout_controller_task_handle, TEST_CORE);
	if(status != pdPASS)
	{
		ESP_LOGE(TAG, "Failer create controller_task_handle");
	}
	


	ESP_LOGI(TAG, "Tasks and queue create susesfuly");	
}






















