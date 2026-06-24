#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Engine/EngineTypes.h"
#include "Helper_ToString.h"

#include "InputCoreTypes.h"
#include "Input/Events.h"

#include "Components/SlateWrapperTypes.h"

FAngelscriptBinds::FBind Bind_InputEvents(FAngelscriptBinds::EOrder::Late, []
{
	auto FKey_ = FAngelscriptBinds::ExistingClass("FKey");
	FKey_.Constructor("void f(const FName& KeyName)", [](FKey* Key, const FName& KeyName)
	{
		new(Key) FKey(KeyName);
	});

	auto FName_ = FAngelscriptBinds::ExistingClass("FName");
	FName_.Method("FKey opImplConv() const", [](const FName& Name) -> FKey
	{
		return FKey(Name);
	});

	FKey_.Method("bool IsValid() const", &FKey::IsValid);
	FKey_.Method("bool IsModifierKey() const", &FKey::IsModifierKey);
	FKey_.Method("bool IsGamepadKey() const", &FKey::IsGamepadKey);
	FKey_.Method("bool IsTouch() const", &FKey::IsTouch);
	FKey_.Method("bool IsMouseButton() const", &FKey::IsMouseButton);
	FKey_.Method("bool IsFloatAxis() const", &FKey::IsFloatAxis);
	FKey_.Method("bool IsVectorAxis() const", &FKey::IsVectorAxis);
	FKey_.Method("FText GetDisplayName(bool bLongDisplayName = true) const", &FKey::GetDisplayName);
	FKey_.Method("FName GetKeyName() const", &FKey::GetFName);

	FKey_.Method("bool opEquals(const FKey& Other) const",
	[](const FKey& A, const FKey& B) -> bool
	{
		return A == B;
	});

	FToStringHelper::Register(TEXT("FKey"), [](void* Ptr, FString& Str)
	{
		Str += ((FKey*)Ptr)->ToString();
	});

	auto FKeyEvent_ = FAngelscriptBinds::ExistingClass("FKeyEvent");
	FKeyEvent_.Method("bool IsRepeat() const", &FKeyEvent::IsRepeat);
	FKeyEvent_.Method("bool IsShiftDown() const", &FKeyEvent::IsShiftDown);
	FKeyEvent_.Method("bool IsLeftShiftDown() const", &FKeyEvent::IsLeftShiftDown);
	FKeyEvent_.Method("bool IsRightShiftDown() const", &FKeyEvent::IsRightShiftDown);
	FKeyEvent_.Method("bool IsControlDown() const", &FKeyEvent::IsControlDown);
	FKeyEvent_.Method("bool IsLeftControlDown() const", &FKeyEvent::IsLeftControlDown);
	FKeyEvent_.Method("bool IsRightControlDown() const", &FKeyEvent::IsRightControlDown);
	FKeyEvent_.Method("bool IsAltDown() const", &FKeyEvent::IsAltDown);
	FKeyEvent_.Method("bool IsLeftAltDown() const", &FKeyEvent::IsLeftAltDown);
	FKeyEvent_.Method("bool IsRightAltDown() const", &FKeyEvent::IsRightAltDown);
	FKeyEvent_.Method("bool IsCommandDown() const", &FKeyEvent::IsCommandDown);
	FKeyEvent_.Method("bool IsLeftCommandDown() const", &FKeyEvent::IsLeftCommandDown);
	FKeyEvent_.Method("bool IsRightCommandDown() const", &FKeyEvent::IsRightCommandDown);
	FKeyEvent_.Method("bool AreCapsLocked() const", &FKeyEvent::AreCapsLocked);
	FKeyEvent_.Method("uint32 GetUserIndex() const", &FKeyEvent::GetUserIndex);

	FKeyEvent_.Method("FKey GetKey() const", &FKeyEvent::GetKey);
	FKeyEvent_.Method("uint32 GetCharacter() const", &FKeyEvent::GetCharacter);
	FKeyEvent_.Method("FKey GetKeyCode() const", &FKeyEvent::GetKeyCode);

	auto FPointerEvent_ = FAngelscriptBinds::ExistingClass("FPointerEvent");
	FPointerEvent_.Method("bool IsRepeat() const", &FPointerEvent::IsRepeat);
	FPointerEvent_.Method("bool IsShiftDown() const", &FPointerEvent::IsShiftDown);
	FPointerEvent_.Method("bool IsLeftShiftDown() const", &FPointerEvent::IsLeftShiftDown);
	FPointerEvent_.Method("bool IsRightShiftDown() const", &FPointerEvent::IsRightShiftDown);
	FPointerEvent_.Method("bool IsControlDown() const", &FPointerEvent::IsControlDown);
	FPointerEvent_.Method("bool IsLeftControlDown() const", &FPointerEvent::IsLeftControlDown);
	FPointerEvent_.Method("bool IsRightControlDown() const", &FPointerEvent::IsRightControlDown);
	FPointerEvent_.Method("bool IsAltDown() const", &FPointerEvent::IsAltDown);
	FPointerEvent_.Method("bool IsLeftAltDown() const", &FPointerEvent::IsLeftAltDown);
	FPointerEvent_.Method("bool IsRightAltDown() const", &FPointerEvent::IsRightAltDown);
	FPointerEvent_.Method("bool IsCommandDown() const", &FPointerEvent::IsCommandDown);
	FPointerEvent_.Method("bool IsLeftCommandDown() const", &FPointerEvent::IsLeftCommandDown);
	FPointerEvent_.Method("bool IsRightCommandDown() const", &FPointerEvent::IsRightCommandDown);
	FPointerEvent_.Method("bool AreCapsLocked() const", &FPointerEvent::AreCapsLocked);
	FPointerEvent_.Method("uint32 GetUserIndex() const", &FPointerEvent::GetUserIndex);

	FPointerEvent_.Method("const FVector2D& GetScreenSpacePosition() const", &FPointerEvent::GetScreenSpacePosition);
	FPointerEvent_.Method("const FVector2D& GetLastScreenSpacePosition() const", &FPointerEvent::GetLastScreenSpacePosition);
	FPointerEvent_.Method("FVector2D GetCursorDelta() const", &FPointerEvent::GetCursorDelta);
	FPointerEvent_.Method("bool IsMouseButtonDown(FKey MouseButton) const", &FPointerEvent::IsMouseButtonDown);
	FPointerEvent_.Method("FKey GetEffectingButton() const", &FPointerEvent::GetEffectingButton);
	FPointerEvent_.Method("float GetWheelDelta() const", &FPointerEvent::GetWheelDelta);
	FPointerEvent_.Method("uint32 GetPointerIndex() const", &FPointerEvent::GetPointerIndex);
	FPointerEvent_.Method("uint32 GetTouchpadIndex() const", &FPointerEvent::GetTouchpadIndex);
	FPointerEvent_.Method("float GetTouchForce() const", &FPointerEvent::GetTouchForce);
	FPointerEvent_.Method("bool IsTouchEvent() const", &FPointerEvent::IsTouchEvent);
	FPointerEvent_.Method("bool IsTouchForceChangedEvent() const", &FPointerEvent::IsTouchForceChangedEvent);
	FPointerEvent_.Method("bool IsTouchFirstMoveEvent() const", &FPointerEvent::IsTouchFirstMoveEvent);
	FPointerEvent_.Method("const FVector2D& GetGestureDelta() const", &FPointerEvent::GetGestureDelta);
	FPointerEvent_.Method("bool IsDirectionInvertedFromDevice() const", &FPointerEvent::IsDirectionInvertedFromDevice);

	{
		FAngelscriptBinds::FNamespace ns("FEventReply");

		FAngelscriptBinds::BindGlobalFunction("FEventReply Handled()", []() -> FEventReply
		{
			return FEventReply(true);
		});

		FAngelscriptBinds::BindGlobalFunction("FEventReply Unhandled()", []() -> FEventReply
		{
			return FEventReply(false);
		});
	}

	{
		FAngelscriptBinds::FNamespace ns("EKeys");

#define BIND_EKEYS(Key) FAngelscriptBinds::BindGlobalVariable("const FKey " #Key, &EKeys::Key);

		BIND_EKEYS(AnyKey);

		BIND_EKEYS(MouseX);
		BIND_EKEYS(MouseY);
		BIND_EKEYS(MouseScrollUp);
		BIND_EKEYS(MouseScrollDown);
		BIND_EKEYS(MouseWheelAxis);

		BIND_EKEYS(LeftMouseButton);
		BIND_EKEYS(RightMouseButton);
		BIND_EKEYS(MiddleMouseButton);
		BIND_EKEYS(ThumbMouseButton);
		BIND_EKEYS(ThumbMouseButton2);

		BIND_EKEYS(BackSpace);
		BIND_EKEYS(Tab);
		BIND_EKEYS(Enter);
		BIND_EKEYS(Pause);

		BIND_EKEYS(CapsLock);
		BIND_EKEYS(Escape);
		BIND_EKEYS(SpaceBar);
		BIND_EKEYS(PageUp);
		BIND_EKEYS(PageDown);
		BIND_EKEYS(End);
		BIND_EKEYS(Home);

		BIND_EKEYS(Left);
		BIND_EKEYS(Up);
		BIND_EKEYS(Right);
		BIND_EKEYS(Down);

		BIND_EKEYS(Insert);
		BIND_EKEYS(Delete);

		BIND_EKEYS(Zero);
		BIND_EKEYS(One);
		BIND_EKEYS(Two);
		BIND_EKEYS(Three);
		BIND_EKEYS(Four);
		BIND_EKEYS(Five);
		BIND_EKEYS(Six);
		BIND_EKEYS(Seven);
		BIND_EKEYS(Eight);
		BIND_EKEYS(Nine);

		BIND_EKEYS(A);
		BIND_EKEYS(B);
		BIND_EKEYS(C);
		BIND_EKEYS(D);
		BIND_EKEYS(E);
		BIND_EKEYS(F);
		BIND_EKEYS(G);
		BIND_EKEYS(H);
		BIND_EKEYS(I);
		BIND_EKEYS(J);
		BIND_EKEYS(K);
		BIND_EKEYS(L);
		BIND_EKEYS(M);
		BIND_EKEYS(N);
		BIND_EKEYS(O);
		BIND_EKEYS(P);
		BIND_EKEYS(Q);
		BIND_EKEYS(R);
		BIND_EKEYS(S);
		BIND_EKEYS(T);
		BIND_EKEYS(U);
		BIND_EKEYS(V);
		BIND_EKEYS(W);
		BIND_EKEYS(X);
		BIND_EKEYS(Y);
		BIND_EKEYS(Z);

		BIND_EKEYS(NumPadZero);
		BIND_EKEYS(NumPadOne);
		BIND_EKEYS(NumPadTwo);
		BIND_EKEYS(NumPadThree);
		BIND_EKEYS(NumPadFour);
		BIND_EKEYS(NumPadFive);
		BIND_EKEYS(NumPadSix);
		BIND_EKEYS(NumPadSeven);
		BIND_EKEYS(NumPadEight);
		BIND_EKEYS(NumPadNine);

		BIND_EKEYS(Multiply);
		BIND_EKEYS(Add);
		BIND_EKEYS(Subtract);
		BIND_EKEYS(Decimal);
		BIND_EKEYS(Divide);

		BIND_EKEYS(F1);
		BIND_EKEYS(F2);
		BIND_EKEYS(F3);
		BIND_EKEYS(F4);
		BIND_EKEYS(F5);
		BIND_EKEYS(F6);
		BIND_EKEYS(F7);
		BIND_EKEYS(F8);
		BIND_EKEYS(F9);
		BIND_EKEYS(F10);
		BIND_EKEYS(F11);
		BIND_EKEYS(F12);

		BIND_EKEYS(NumLock);

		BIND_EKEYS(ScrollLock);

		BIND_EKEYS(LeftShift);
		BIND_EKEYS(RightShift);
		BIND_EKEYS(LeftControl);
		BIND_EKEYS(RightControl);
		BIND_EKEYS(LeftAlt);
		BIND_EKEYS(RightAlt);
		BIND_EKEYS(LeftCommand);
		BIND_EKEYS(RightCommand);

		BIND_EKEYS(Semicolon);
		BIND_EKEYS(Equals);
		BIND_EKEYS(Comma);
		BIND_EKEYS(Underscore);
		BIND_EKEYS(Hyphen);
		BIND_EKEYS(Period);
		BIND_EKEYS(Slash);
		BIND_EKEYS(Tilde);
		BIND_EKEYS(LeftBracket);
		BIND_EKEYS(Backslash);
		BIND_EKEYS(RightBracket);
		BIND_EKEYS(Apostrophe);

		BIND_EKEYS(Ampersand);
		BIND_EKEYS(Asterix);
		BIND_EKEYS(Caret);
		BIND_EKEYS(Colon);
		BIND_EKEYS(Dollar);
		BIND_EKEYS(Exclamation);
		BIND_EKEYS(LeftParantheses);
		BIND_EKEYS(RightParantheses);
		BIND_EKEYS(Quote);

		BIND_EKEYS(A_AccentGrave);
		BIND_EKEYS(E_AccentGrave);
		BIND_EKEYS(E_AccentAigu);
		BIND_EKEYS(C_Cedille);
		BIND_EKEYS(Section);

		// Platform Keys
		// These keys platform specific versions of keys that go by different names.
		// The delete key is a good example, on Windows Delete is the virtual key for Delete.
		// On Macs, the Delete key is the virtual key for BackSpace.
		BIND_EKEYS(Platform_Delete);

		// Gamepad Keys
		BIND_EKEYS(Gamepad_LeftX);
		BIND_EKEYS(Gamepad_LeftY);
		BIND_EKEYS(Gamepad_RightX);
		BIND_EKEYS(Gamepad_RightY);
		BIND_EKEYS(Gamepad_LeftTriggerAxis);
		BIND_EKEYS(Gamepad_RightTriggerAxis);

		BIND_EKEYS(Gamepad_LeftThumbstick);
		BIND_EKEYS(Gamepad_RightThumbstick);
		BIND_EKEYS(Gamepad_Special_Left);
		BIND_EKEYS(Gamepad_Special_Left_X);
		BIND_EKEYS(Gamepad_Special_Left_Y);
		BIND_EKEYS(Gamepad_Special_Right);
		BIND_EKEYS(Gamepad_FaceButton_Bottom);
		BIND_EKEYS(Gamepad_FaceButton_Right);
		BIND_EKEYS(Gamepad_FaceButton_Left);
		BIND_EKEYS(Gamepad_FaceButton_Top);
		BIND_EKEYS(Gamepad_LeftShoulder);
		BIND_EKEYS(Gamepad_RightShoulder);
		BIND_EKEYS(Gamepad_LeftTrigger);
		BIND_EKEYS(Gamepad_RightTrigger);
		BIND_EKEYS(Gamepad_DPad_Up);
		BIND_EKEYS(Gamepad_DPad_Down);
		BIND_EKEYS(Gamepad_DPad_Right);
		BIND_EKEYS(Gamepad_DPad_Left);

		// Virtual key codes used for input axis button press/release emulation
		BIND_EKEYS(Gamepad_LeftStick_Up);
		BIND_EKEYS(Gamepad_LeftStick_Down);
		BIND_EKEYS(Gamepad_LeftStick_Right);
		BIND_EKEYS(Gamepad_LeftStick_Left);

		BIND_EKEYS(Gamepad_RightStick_Up);
		BIND_EKEYS(Gamepad_RightStick_Down);
		BIND_EKEYS(Gamepad_RightStick_Right);
		BIND_EKEYS(Gamepad_RightStick_Left);

		BIND_EKEYS(Tilt);
		BIND_EKEYS(RotationRate);
		BIND_EKEYS(Gravity);
		BIND_EKEYS(Acceleration);

		// Gestures
		BIND_EKEYS(Gesture_Pinch);
		BIND_EKEYS(Gesture_Flick);
		BIND_EKEYS(Gesture_Rotate);

		// Motion Controllers
		//		Left Controller
		BIND_EKEYS(MotionController_Left_FaceButton1);
		BIND_EKEYS(MotionController_Left_FaceButton2);
		BIND_EKEYS(MotionController_Left_FaceButton3);
		BIND_EKEYS(MotionController_Left_FaceButton4);
		BIND_EKEYS(MotionController_Left_FaceButton5);
		BIND_EKEYS(MotionController_Left_FaceButton6);
		BIND_EKEYS(MotionController_Left_FaceButton7);
		BIND_EKEYS(MotionController_Left_FaceButton8);

		BIND_EKEYS(MotionController_Left_Shoulder);
		BIND_EKEYS(MotionController_Left_Trigger);

		BIND_EKEYS(MotionController_Left_Grip1);
		BIND_EKEYS(MotionController_Left_Grip2);

		BIND_EKEYS(MotionController_Left_Thumbstick);
		BIND_EKEYS(MotionController_Left_Thumbstick_Up);
		BIND_EKEYS(MotionController_Left_Thumbstick_Down);
		BIND_EKEYS(MotionController_Left_Thumbstick_Left);
		BIND_EKEYS(MotionController_Left_Thumbstick_Right);

		//		Right Controller
		BIND_EKEYS(MotionController_Right_FaceButton1);
		BIND_EKEYS(MotionController_Right_FaceButton2);
		BIND_EKEYS(MotionController_Right_FaceButton3);
		BIND_EKEYS(MotionController_Right_FaceButton4);
		BIND_EKEYS(MotionController_Right_FaceButton5);
		BIND_EKEYS(MotionController_Right_FaceButton6);
		BIND_EKEYS(MotionController_Right_FaceButton7);
		BIND_EKEYS(MotionController_Right_FaceButton8);

		BIND_EKEYS(MotionController_Right_Shoulder);
		BIND_EKEYS(MotionController_Right_Trigger);

		BIND_EKEYS(MotionController_Right_Grip1);
		BIND_EKEYS(MotionController_Right_Grip2);

		BIND_EKEYS(MotionController_Right_Thumbstick);
		BIND_EKEYS(MotionController_Right_Thumbstick_Up);
		BIND_EKEYS(MotionController_Right_Thumbstick_Down);
		BIND_EKEYS(MotionController_Right_Thumbstick_Left);
		BIND_EKEYS(MotionController_Right_Thumbstick_Right);
		 
		//   Motion Controller Axes
		//		Left Controller
		BIND_EKEYS(MotionController_Left_Thumbstick_X);
		BIND_EKEYS(MotionController_Left_Thumbstick_Y);
		BIND_EKEYS(MotionController_Left_TriggerAxis);
		BIND_EKEYS(MotionController_Left_Grip1Axis);
		BIND_EKEYS(MotionController_Left_Grip2Axis);

		//		Right Controller
		BIND_EKEYS(MotionController_Right_Thumbstick_X);
		BIND_EKEYS(MotionController_Right_Thumbstick_Y);
		BIND_EKEYS(MotionController_Right_TriggerAxis);
		BIND_EKEYS(MotionController_Right_Grip1Axis);
		BIND_EKEYS(MotionController_Right_Grip2Axis);

		// PS4-specific
		BIND_EKEYS(PS4_Special);

		// Steam Controller Specific
		BIND_EKEYS(Steam_Touch_0);
		BIND_EKEYS(Steam_Touch_1);
		BIND_EKEYS(Steam_Touch_2);
		BIND_EKEYS(Steam_Touch_3);
		BIND_EKEYS(Steam_Back_Left);
		BIND_EKEYS(Steam_Back_Right);

		// Xbox One global speech commands
		BIND_EKEYS(Global_Menu);
		BIND_EKEYS(Global_View);
		BIND_EKEYS(Global_Pause);
		BIND_EKEYS(Global_Play);
		BIND_EKEYS(Global_Back);

		// Android-specific
		BIND_EKEYS(Android_Back);
		BIND_EKEYS(Android_Volume_Up);
		BIND_EKEYS(Android_Volume_Down);
		BIND_EKEYS(Android_Menu);

		// Virtual buttons that use other buttons depending on the platform
		BIND_EKEYS(Virtual_Accept);
		BIND_EKEYS(Virtual_Back);

		BIND_EKEYS(Invalid);

#undef BIND_EKEYS
	}
});
