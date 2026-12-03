import { requireNativeComponent, ViewProps } from 'react-native';

export interface VrHeadsetViewProps extends ViewProps {
  showTestGrid?: boolean;
}

export const VrHeadsetView = requireNativeComponent<VrHeadsetViewProps>('VrHeadsetView');
