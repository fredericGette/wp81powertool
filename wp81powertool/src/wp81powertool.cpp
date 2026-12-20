// wp81powertool.cpp : Defines the entry point for the console application.
//

#include "stdafx.h"
#include "getopt.h"
#include "bluetooth.h"
#include "vibration.h"
#include "battery.h"
#include "oempanel.h"
#include "rtc.h"
#include "screenlock.h"
#include "sensors.h"
#include "ntp.h"
#include "capture.h"
#include "pil.h"
#include "wcndump.h"

#define ACTION_BT_RADIO_ON 1
#define ACTION_BT_RADIO_OFF 2
#define ACTION_QUERY_BT_RADIO 3
#define ACTION_VIBRATE 4
#define ACTION_QUERY_BATTERY 5
#define ACTION_QUERY_OEM_PANEL 6
#define ACTION_LCD_ON 7
#define ACTION_LCD_OFF 8
#define ACTION_LCD_BRIGHTNESS_HIGH 9
#define ACTION_LCD_BRIGHTNESS_MEDIUM 10
#define ACTION_LCD_BRIGHTNESS_LOW 11
#define ACTION_LCD_BRIGHTNESS_EXTRA_LOW 12
#define ACTION_RTC_ALARM_SET 13
#define ACTION_RTC_ALARM_UNSET 14
#define ACTION_QUERY_RTC_ALARM 15
#define ACTION_SCREEN_UNLOCK 16
#define ACTION_RTC_ALARM_SET_AT 17
#define ACTION_QUERY_LIGHT_SENSOR 18
#define ACTION_QUERY_PROXIMITY_SENSOR 19
#define ACTION_QUERY_ACCELEROMETER 20
#define ACTION_NTP_SYNC 21
#define ACTION_SCREEN_CAPTURE 22
#define ACTION_PIL_UNLOAD_WCN 23
#define ACTION_DUMP_WCN 24


BOOL verbose;

static void usage(char *programName)
{
	printf("%s - Power tools\n"
		"Usage:\n", programName);
	printf("\t%s [options]\n", programName);
	printf("options:\n"
		"\t-h, --help                Show help options\n"
		"\t-v, --verbose             Increase verbosity\n"
		"\t-b, --btradio {on|off}    Activate/Deactivate Bluetooth radio\n"
		"\t-n, --vibrate {mV} {ms}   Activate vibration with a drive voltage of 1200-3100 mV\n"
		"\t                          (steps of 100) during N milliseconds; 0 mV = silence\n"
		"\t-s, --screen {on|off|unlock} Switch on/off the LCD screen, or unlock it\n"
		"\t-l, --brightness {extra-low|low|medium|high} Set LCD brightness level\n"	
		"\t-a, --alarm {seconds|off} Set the RTC alarm N seconds from now, or unset it\n"
		"\t-a, --alarm {days} {hh:mm:ss} Set the RTC alarm N days from today (0 = today) at the given time\n"
		"\t-t, --ntp                 Update the clock now from the NTP server\n"
		"\t-c, --capture {file.png}  Save a capture of the screen as a PNG file\n"
		"\t-u, --pil-unload-wcn      Unload the WCN image (PAS Shutdown ch.6) to unlock its xPU\n"
		"\t-d, --dump-wcn            Unlock and dump the WCN carve-out to C:\\Data\\Users\\Public\\wcn.bin\n"
		"\t-q, --query {help|...}    Display \'query\' option usage\n");
}

static void queryUsage(char *programName)
{
	printf("%s - Power tools\n"
		"Query usage:\n", programName);
	printf("\t%s --query [options]\n", programName);
	printf("options:\n"
		"\thelp            Display this help\n"
		"\tbtradio         Display state of the Bluetooth radio\n"
		"\tbattery         Display charge, voltage, temperature and current of the battery\n"
		"\toempanel        Display Nokia LCD panel information\n"
		"\trtcalarm        Display RTC time and alarm\n"
		"\tlightSensor     Display the ambient light (lux) and the raw data of the light sensor\n"
		"\tproximitySensor Display the state and the raw data of the proximity sensor\n"
		"\taccelerometer   Display the X, Y, Z acceleration (g) and the raw data of the accelerometer\n");
}

// Parses a time of the day "hh:mm:ss" (24-hour clock).
static BOOL ParseTime(const char *text, DWORD *hour, DWORD *minute, DWORD *second)
{
	DWORD values[3];
	const char *p = text;
	for (int i = 0; i < 3; i++)
	{
		if (*p < '0' || *p > '9')
		{
			return FALSE;
		}
		char *end;
		values[i] = strtoul(p, &end, 10);
		if (end - p > 2 || *end != (i < 2 ? ':' : '\0'))
		{
			return FALSE;
		}
		p = end + 1;
	}
	if (values[0] > 23 || values[1] > 59 || values[2] > 59)
	{
		return FALSE;
	}
	*hour = values[0];
	*minute = values[1];
	*second = values[2];
	return TRUE;
}

static const struct option main_options[] = {
	{ "help",      no_argument,       NULL, 'h' },
	{ "verbose",   no_argument,       NULL, 'v' },
	{ "btradio",   required_argument, NULL, 'b' },
	{ "vibrate",   required_argument, NULL, 'n' },
	{ "screen",    required_argument, NULL, 's' },
	{ "brigthness",required_argument, NULL, 'l' },
	{ "alarm",     required_argument, NULL, 'a' },
	{ "ntp",       no_argument,       NULL, 't' },
	{ "capture",   required_argument, NULL, 'c' },
	{ "pil-unload-wcn", no_argument,  NULL, 'u' },
	{ "dump-wcn",  no_argument,       NULL, 'd' },
	{ "query",     required_argument, NULL, 'q' },
	{}
};

int main(int argc, char* argv[])
{
	int exit_status = EXIT_SUCCESS;
	DWORD action;
	DWORD vibrationVoltage;
	DWORD vibrationDuration;
	DWORD alarmDelay;
	DWORD alarmDays, alarmHour, alarmMinute, alarmSecond;
	char *capturePath = NULL;

	for (;;) {
		int opt;

		opt = getopt_long(argc, argv,
			"hvtudb:q:n:s:l:a:c:",
			main_options, NULL);

		if (opt < 0) {
			// no more option to parse
			break;
		}

		switch (opt) {
		case 'h':
			usage(argv[0]);
			return EXIT_SUCCESS;
		case 'v':
			printf("Verbose mode\n");
			verbose = TRUE;
			break;
		case 'b':
			if (_stricmp("on", optarg) != 0 && _stricmp("off", optarg) != 0)
			{
				printf("Unknown argument [%s]\n", optarg);
				usage(argv[0]);
				return EXIT_FAILURE;
			}
			if (_stricmp("on", optarg) == 0)
			{
				action = ACTION_BT_RADIO_ON;
			}
			else
			{
				action = ACTION_BT_RADIO_OFF;
			}
			break;
		case 't':
			action = ACTION_NTP_SYNC;
			break;
		case 'c':
			capturePath = optarg;
			action = ACTION_SCREEN_CAPTURE;
			break;
		case 'q':
			if (_stricmp("help", optarg) == 0)
			{
				queryUsage(argv[0]);
				return EXIT_SUCCESS;
			}
			else if (_stricmp("btradio", optarg) == 0)
			{
				action = ACTION_QUERY_BT_RADIO;
			}
			else if (_stricmp("battery", optarg) == 0)
			{
				action = ACTION_QUERY_BATTERY;
			}
			else if (_stricmp("oempanel", optarg) == 0)
			{
				action = ACTION_QUERY_OEM_PANEL;
			}
			else if (_stricmp("rtcalarm", optarg) == 0)
			{
				action = ACTION_QUERY_RTC_ALARM;
			}
			else if (_stricmp("lightSensor", optarg) == 0)
			{
				action = ACTION_QUERY_LIGHT_SENSOR;
			}
			else if (_stricmp("proximitySensor", optarg) == 0)
			{
				action = ACTION_QUERY_PROXIMITY_SENSOR;
			}
			else if (_stricmp("accelerometer", optarg) == 0)
			{
				action = ACTION_QUERY_ACCELEROMETER;
			}
			else
			{
				printf("Unknown argument [%s]\n", optarg);
				queryUsage(argv[0]);
				return EXIT_FAILURE;
			}
			break;
		case 'n':
		{
			// Second parameter of the option: the duration
			if (optind >= argc)
			{
				printf("Missing vibration duration.\n");
				usage(argv[0]);
				return EXIT_FAILURE;
			}
			char *durationArg = argv[optind++];
			char *end;
			vibrationVoltage = strtoul(optarg, &end, 10);
			if (*optarg < '0' || *optarg > '9' || *end != '\0'
				|| (vibrationVoltage != 0 && (vibrationVoltage < VIB_VOLTAGE_MIN_MV || vibrationVoltage > VIB_VOLTAGE_MAX_MV || vibrationVoltage % 100 != 0)))
			{
				printf("Vibration voltage must be 0 or a number of millivolts between %d and %d, in steps of 100 [%s].\n", VIB_VOLTAGE_MIN_MV, VIB_VOLTAGE_MAX_MV, optarg);
				usage(argv[0]);
				return EXIT_FAILURE;
			}
			vibrationDuration = strtoul(durationArg, &end, 10);
			if (*durationArg < '0' || *durationArg > '9' || *end != '\0' || vibrationDuration == 0)
			{
				printf("Vibration duration must be a positive number of milliseconds [%s].\n", durationArg);
				usage(argv[0]);
				return EXIT_FAILURE;
			}
			action = ACTION_VIBRATE;
			break;
		}
		case 's':
			if (_stricmp("on", optarg) != 0 && _stricmp("off", optarg) != 0 && _stricmp("unlock", optarg) != 0)
			{
				printf("Unknown argument [%s]\n", optarg);
				usage(argv[0]);
				return EXIT_FAILURE;
			}
			if (_stricmp("on", optarg) == 0)
			{
				action = ACTION_LCD_ON;
			}
			else if (_stricmp("unlock", optarg) == 0)
			{
				action = ACTION_SCREEN_UNLOCK;
			}
			else
			{
				action = ACTION_LCD_OFF;
			}
			break;
		case 'l':
			if (_stricmp("extra-low", optarg) != 0 && _stricmp("low", optarg) != 0
				&& _stricmp("medium", optarg) != 0 && _stricmp("high", optarg) != 0)
			{
				printf("Unknown argument [%s]\n", optarg);
				usage(argv[0]);
				return EXIT_FAILURE;
			}
			if (_stricmp("extra-low", optarg) == 0)
			{
				action = ACTION_LCD_BRIGHTNESS_EXTRA_LOW;
			}
			else if (_stricmp("low", optarg) == 0)
			{
				action = ACTION_LCD_BRIGHTNESS_LOW;
			}
			else if (_stricmp("medium", optarg) == 0)
			{
				action = ACTION_LCD_BRIGHTNESS_MEDIUM;
			}
			else
			{
				action = ACTION_LCD_BRIGHTNESS_HIGH;
			}
			break;
		case 'a':
			if (_stricmp("off", optarg) == 0)
			{
				action = ACTION_RTC_ALARM_UNSET;
			}
			else
			{
				char *end;
				alarmDelay = strtoul(optarg, &end, 10);
				if (*optarg < '0' || *optarg > '9' || *end != '\0')
				{
					printf("Alarm must be a number of seconds, a number of days followed by hh:mm:ss, or 'off' [%s].\n", optarg);
					usage(argv[0]);
					return EXIT_FAILURE;
				}
				// Optional second parameter of the option: the time of the day
				if (optind < argc && ParseTime(argv[optind], &alarmHour, &alarmMinute, &alarmSecond))
				{
					optind++;
					alarmDays = alarmDelay;
					action = ACTION_RTC_ALARM_SET_AT;
				}
				else if (alarmDelay == 0)
				{
					printf("Alarm delay must be a positive number of seconds [%s].\n", optarg);
					usage(argv[0]);
					return EXIT_FAILURE;
				}
				else
				{
					action = ACTION_RTC_ALARM_SET;
				}
			}
			break;
		case 'u':
			action = ACTION_PIL_UNLOAD_WCN;
			break;
		case 'd':
			action = ACTION_DUMP_WCN;
			break;
		default:
			usage(argv[0]);
			return EXIT_FAILURE;
		}
	}

	switch (action)
	{
	case ACTION_BT_RADIO_ON:
		return ChangeRadioState(TRUE);
	case ACTION_BT_RADIO_OFF:
		return ChangeRadioState(FALSE);
	case ACTION_QUERY_BT_RADIO:
		return QueryRadioState();
	case ACTION_VIBRATE:
		return vibrate(vibrationVoltage, vibrationDuration);
	case ACTION_QUERY_BATTERY:
		return QueryBattery();
	case ACTION_QUERY_OEM_PANEL:
		return InfoOemPanel();
	case ACTION_LCD_ON:
		return ChangeLCDState(TRUE);
	case ACTION_LCD_OFF:
		return ChangeLCDState(FALSE);
	case ACTION_SCREEN_UNLOCK:
		return UnlockScreen();
	case ACTION_LCD_BRIGHTNESS_EXTRA_LOW:
		return ChangeBrightness(1);
	case ACTION_LCD_BRIGHTNESS_LOW:
		return ChangeBrightness(3);
	case ACTION_LCD_BRIGHTNESS_MEDIUM:
		return ChangeBrightness(4);
	case ACTION_LCD_BRIGHTNESS_HIGH:
		return ChangeBrightness(5);
	case ACTION_RTC_ALARM_SET:
		return SetRtcAlarm(alarmDelay);
	case ACTION_RTC_ALARM_SET_AT:
		return SetRtcAlarmAt(alarmDays, alarmHour, alarmMinute, alarmSecond);
	case ACTION_RTC_ALARM_UNSET:
		return UnsetRtcAlarm();
	case ACTION_QUERY_RTC_ALARM:
		return QueryRtcAlarm();
	case ACTION_QUERY_LIGHT_SENSOR:
		return QueryLightSensor();
	case ACTION_QUERY_PROXIMITY_SENSOR:
		return QueryProximitySensor();
	case ACTION_NTP_SYNC:
		return SyncClockWithNtp();
	case ACTION_QUERY_ACCELEROMETER:
		return QueryAccelerometer();
	case ACTION_SCREEN_CAPTURE:
		return CaptureScreenToFile(capturePath);
	case ACTION_PIL_UNLOAD_WCN:
		return PilUnloadWcn();
	case ACTION_DUMP_WCN:
		return DumpWcn();
	}

	return exit_status;
}

