/* Build in the ARM runtime environment with the pinned ART headers and
 * libandroid.so.0 + libandroidfw.so. No APK, display or Java VM required. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <android/configuration.h>
#include <androidfw/androidfw_c_api.h>

/* Normally provided by the ATL graphical launcher. No window is used here. */
void *window;
unsigned long main_thread_id;

#define CHECK(field, value) assert(AConfiguration_get##field(a) == (value))
#define SET(field, value) AConfiguration_set##field(a, value)

int main(void)
{
	setenv("ATL_IS_TELEVISION", "1", 1);
	setenv("ATL_DENSITY", "320", 1);
	setenv("ATL_TV_NIGHT", "0", 1);
	AConfiguration *a = AConfiguration_new(), *b = AConfiguration_new();
	assert(a && b && a != b);
	CHECK(Density, 0);
	CHECK(ScreenWidthDp, 0);
	assert(AConfiguration_diff(a, b) == 0);
	SET(Density, 320);
	assert(AConfiguration_diff(a, b) == ACONFIGURATION_DENSITY);
	SET(Orientation, 1);
	assert(AConfiguration_isBetterThan(a, b, NULL));
	AConfiguration_setOrientation(b, 2);
	assert(!AConfiguration_match(a, b));
	SET(Orientation, 2);
	assert(AConfiguration_match(a, b));
	SET(GrammaticalGender, 2);
	SET(KeysHidden, 3);
	SET(NavHidden, 2);
	SET(ScreenSize, 3);
	SET(ScreenLong, 2);
	SET(ScreenRound, 2);
	SET(LayoutDirection, 2);
	SET(UiModeType, 4);
	SET(UiModeNight, 1);
	CHECK(KeysHidden, 3); CHECK(NavHidden, 2); CHECK(GrammaticalGender, 2);
	CHECK(ScreenSize, 3); CHECK(ScreenLong, 2); CHECK(LayoutDirection, 2);
	CHECK(ScreenRound, 2); CHECK(UiModeType, 4); CHECK(UiModeNight, 1);
	AConfiguration_setLanguage(a, "de");
	AConfiguration_setCountry(a, "AT");
	AConfiguration_copy(b, a);
	AConfiguration_copy(a, a);
	assert(!AConfiguration_diff(a, b));
	AConfiguration_setLanguage(b, "fr");
	assert(AConfiguration_diff(a, b) & ACONFIGURATION_LOCALE);
	char text[3] = {0,0,'!'};
	AConfiguration_getLanguage(a, text);
	assert(!memcmp(text, "de!", 3));
	AConfiguration_getCountry(a, text);
	assert(!memcmp(text, "AT!", 3));

	struct AssetManager *am = AssetManager_new();
	struct ResTable_config tv = {.density=240, .sdkVersion=33, .screenWidthDp=1280,
		.screenHeightDp=720, .screenLayout=0x83, .uiMode=0x24,
		.mcc=310, .mnc=12, .orientation=2, .navigation=2, .keyboard=1, .touchscreen=1};
	AssetManager_lock(am);
	AssetManager_setConfiguration(am, &tv);
	AssetManager_setNdkExtras(am, "ar-EG", 2, 0x183);
	AssetManager_unlock(am);
	AConfiguration_fromAssetManager(a, (AAssetManager *)am);
	CHECK(Mcc,310); CHECK(Mnc,12); CHECK(Density,240); CHECK(SdkVersion,33);
	CHECK(ScreenWidthDp,1280); CHECK(ScreenHeightDp,720); CHECK(SmallestScreenWidthDp,720);
	CHECK(Navigation,2); CHECK(NavHidden,1); CHECK(KeysHidden,2);
	CHECK(Touchscreen,1); CHECK(Keyboard,1); CHECK(LayoutDirection,2);
	CHECK(UiModeType,4); CHECK(UiModeNight,2); CHECK(Orientation,2); CHECK(ScreenRound,1);
	AConfiguration_getLanguage(a, text); assert(!memcmp(text, "ar!", 3));
	AConfiguration_getCountry(a, text); assert(!memcmp(text, "EG!", 3));
	AssetManager_lock(am);
	AssetManager_setConfiguration(am, &(struct ResTable_config){.sdkVersion=31});
	AssetManager_setNdkExtras(am, "en-", 0, 0);
	AssetManager_unlock(am);
	CHECK(Density,240);
	AConfiguration_fromAssetManager(a, (AAssetManager *)am);
	CHECK(Density,320); CHECK(SdkVersion,31); CHECK(UiModeNight,1);
	CHECK(ScreenWidthDp,960); CHECK(ScreenHeightDp,540);
	AConfiguration_getCountry(a, text); assert(text[0]==0 && text[1]==0 && text[2]=='!');
	AConfiguration_delete(b);
	for (int i=0; i<10000; ++i) {
		b = AConfiguration_new();
		assert(b);
		AConfiguration_copy(b, a);
		assert(!AConfiguration_diff(b, a));
		AConfiguration_delete(b);
	}
	AConfiguration_delete(a);
	puts("NDK configuration OK: 10000 copies, live AssetManager, locale, TV, qualifiers and matching");
}
