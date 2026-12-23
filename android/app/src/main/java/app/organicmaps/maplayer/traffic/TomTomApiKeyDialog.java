package app.organicmaps.maplayer.traffic;

import android.app.Activity;
import android.content.SharedPreferences;
import android.text.InputType;
import android.widget.EditText;
import androidx.annotation.NonNull;
import androidx.preference.PreferenceManager;
import app.organicmaps.R;
import app.organicmaps.sdk.maplayer.traffic.TrafficManager;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;

public final class TomTomApiKeyDialog
{
  private static final String KEY_PROMPTED = "traffic_tomtom_api_key_prompted";

  private TomTomApiKeyDialog() {}

  // Shown when the Traffic layer is enabled without a key, or from Settings.
  // When |enableTraffic| is true (layer toggle), saving also enables traffic;
  // from Settings the key is stored only, leaving the layer state untouched.
  public static void showSetApiKeyDialog(@NonNull Activity activity, boolean enableTraffic)
  {
    EditText input = new EditText(activity);
    input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
    input.setHint(R.string.traffic_tomtom_api_key_hint);

    new MaterialAlertDialogBuilder(activity)
        .setTitle(R.string.traffic_tomtom_api_key_title)
        .setMessage(R.string.traffic_tomtom_api_key_message)
        .setView(input)
        .setPositiveButton(R.string.save, (dialog, which) ->
        {
          String key = input.getText().toString().trim();
          if (!key.isEmpty())
            TrafficManager.INSTANCE.setApiKey(key);
          if (enableTraffic)
            TrafficManager.INSTANCE.setEnabled(true);
        })
        .setNegativeButton(R.string.cancel, (dialog, which) -> {
          if (enableTraffic)
            TrafficManager.INSTANCE.setEnabled(false);
        })
        .setOnCancelListener(dialog -> {
          if (enableTraffic)
            TrafficManager.INSTANCE.setEnabled(false);
        })
        .show();
  }

  // Backwards-compatible entry point used by the layer toggle.
  public static void showIfNeeded(@NonNull Activity activity)
  {
    if (TrafficManager.INSTANCE.hasApiKey())
      return;
    showSetApiKeyDialog(activity, true /* enableTraffic */);
  }

  // Shown once, on the first map launch after the TomTom traffic code ships.
  // Saving stores the key; cancelling never re-prompts automatically.
  public static void showOnFirstLaunchIfNeeded(@NonNull Activity activity)
  {
    SharedPreferences prefs = PreferenceManager.getDefaultSharedPreferences(activity);
    if (prefs.getBoolean(KEY_PROMPTED, false))
      return;
    prefs.edit().putBoolean(KEY_PROMPTED, true).apply();
    if (TrafficManager.INSTANCE.hasApiKey())
      return;
    showSetApiKeyDialog(activity, false /* enableTraffic */);
  }

  // Shown from Settings when a key is already stored.
  public static void showRemoveApiKeyDialog(@NonNull Activity activity)
  {
    new MaterialAlertDialogBuilder(activity)
        .setTitle(R.string.traffic_tomtom_api_key_remove_title)
        .setMessage(R.string.traffic_tomtom_api_key_remove_message)
        .setPositiveButton(R.string.remove, (dialog, which) -> TrafficManager.INSTANCE.clearApiKey())
        .setNegativeButton(R.string.cancel, null)
        .show();
  }
}
