package app.organicmaps.settings;

import android.view.View;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.Keep;
import androidx.preference.Preference;
import app.organicmaps.R;
import app.organicmaps.maplayer.traffic.TomTomApiKeyDialog;
import app.organicmaps.sdk.maplayer.traffic.TrafficManager;
import android.os.Bundle;

@Keep
public class TrafficSettingsFragment extends BaseXmlSettingsFragment
{
  @Override
  protected int getXmlResources()
  {
    return R.xml.prefs_traffic;
  }

  @Override
  public void onViewCreated(@NonNull View view, @Nullable Bundle savedInstanceState)
  {
    super.onViewCreated(view, savedInstanceState);
    updateApiKeySummary();
  }

  @Override
  public void onResume()
  {
    super.onResume();
    updateApiKeySummary();
  }

  @Override
  public boolean onPreferenceTreeClick(Preference preference)
  {
    final String key = preference.getKey();
    if (key != null && key.equals(getString(R.string.pref_traffic_tomtom_api_key)))
    {
      if (TrafficManager.INSTANCE.hasApiKey())
        TomTomApiKeyDialog.showRemoveApiKeyDialog(requireActivity());
      else
        TomTomApiKeyDialog.showSetApiKeyDialog(requireActivity(), false /* enableTraffic */);
      return true;
    }
    return super.onPreferenceTreeClick(preference);
  }

  private void updateApiKeySummary()
  {
    final Preference pref = getPreference(getString(R.string.pref_traffic_tomtom_api_key));
    pref.setSummary(TrafficManager.INSTANCE.hasApiKey()
                        ? R.string.traffic_tomtom_api_key_settings_summary_set
                        : R.string.traffic_tomtom_api_key_settings_summary_unset);
  }
}
